{
  description = "Logos zcash_wallet_ui: the Zcash wallet app. Balances, receive, and wallet management; holds no key material.";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    # Follows this builder: a skewed generated ABI crashes in provider init.
    zcash_wallet_backend = {
      url = "github:logos-co/logos-zcash-wallet-backend";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # The wallet backend's own dependencies. Its flake publishes `packages` only, no
      # `config`, so the builder's runners never find them and Basecamp blocks the app as
      # "not installed"; they are handed to Basecamp here, as the backend's lock pins them.
      # `variant` is `lgx`, or `lgx-portable` for the portable build, which loads only portable
      # packages.
      backendDeps = system: variant:
        let b = inputs.zcash_wallet_backend.inputs;
        in builtins.concatStringsSep " " (map (d: "--dep-package ${d}") [
          "zcash_wallet_core_module=${b.zcash_wallet_core_module.packages.${system}.${variant}}"
          "zcash_node_module=${b.zcash_node_module.packages.${system}.${variant}}"
          "tor_module=${b.zcash_node_module.inputs.tor_module.packages.${system}.${variant}}"
        ]);

      # The runners with those dependencies.
      withDeps = system: apps:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          wrap = name: program: "${pkgs.writeShellScript name ''
            exec ${program} ${backendDeps system "lgx"} "$@"
          ''}";
        in apps // {
          default = apps.default // { program = wrap "zcash-wallet-ui" apps.default.program; };
          ui-tests = { type = "app"; program = wrap "zcash-wallet-ui-tests" apps.ui-tests.program; };
        };
      uiDevWithDeps = system: ui-dev:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.writeShellScriptBin "run-logos-standalone-ui" ''
          exec ${ui-dev}/bin/run-logos-standalone-ui ${backendDeps system "lgx"} "$@"
        '';
      uiDevPortableWithDeps = system: ui-dev-portable:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.writeShellScriptBin "run-logos-standalone-ui-portable" ''
          exec ${ui-dev-portable}/bin/run-logos-standalone-ui-portable ${backendDeps system "lgx-portable"} "$@"
        '';
    in
    module // {
      packages = builtins.mapAttrs (system: packages:
        if system == "x86_64-windows" then packages
        else packages // { ui-dev = uiDevWithDeps system packages.ui-dev; }
          // (if packages ? ui-dev-portable
              then { ui-dev-portable = uiDevPortableWithDeps system packages.ui-dev-portable; }
              else { })) module.packages;
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withDeps system apps)
        module.apps;
    };
}
