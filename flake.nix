{
  description = "Logos zcash_wallet_ui: the Zcash wallet app. Balances, receive, and wallet management; holds no key material.";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    # Follows this builder: a skewed generated ABI crashes in provider init.
    zcash_wallet_backend = {
      url = "github:logos-co/logos-zcash-wallet-backend";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    # contracts/intents.lidl, for the backend's modules().bind_intents(): the
    # file only, so nothing of intents_module is built or bundled.
    logos-intents-module = {
      url = "github:logos-co/logos-intents-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  outputs = inputs@{ logos-module-builder, logos-intents-module, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # An app whose backend asks for this app's intents through intents_module,
      # for tests/intents.mjs. Not shipped.
      probe = logos-module-builder.lib.mkLogosQmlModule {
        src = ./tests/fixtures/intent-probe;
        configFile = ./tests/fixtures/intent-probe/metadata.json;
        flakeInputs = { inherit logos-module-builder logos-intents-module; };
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

      # The runners with those dependencies: `nix run .#ui-tests` also opens the probe beside
      # the app, every request opened at once (no click in the probe's screen to wait for).
      withDeps = system: apps:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          wrap = name: program: extra: "${pkgs.writeShellScript name ''
            exec ${program} ${extra} ${backendDeps system "lgx"} "$@"
          ''}";
        in apps // {
          default = apps.default // { program = wrap "zcash-wallet-ui" apps.default.program ""; };
          ui-tests = {
            type = "app";
            program = wrap "zcash-wallet-ui-tests" apps.ui-tests.program
              "--module ${probe.packages.${system}.install} --intents-attention immediate";
          };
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

      # zcash.wallet.unlock and zcash.accounts.manage through intents_module: the
      # backend module takes deliveries (the glue refuses them all when the backend
      # class has no deliver()), and its own metadata.json, which intents_module
      # reads, provides both.
      intentProvider = system:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          lm = logos-module-builder.inputs.logos-module.packages.${system}.default;
          app = module.packages.${system}.default;
          ext = if pkgs.stdenv.hostPlatform.isDarwin then "dylib" else "so";
        in pkgs.runCommand "zcash-wallet-ui-intent-provider" { nativeBuildInputs = [ pkgs.jq lm ]; } ''
          set -euo pipefail
          plugin=${app}/lib/zcash_wallet_ui_backend_plugin.${ext}
          methods=$(lm methods "$plugin" --json | jq -c '[.[].name]')
          test "$methods" = '["view_endpoint","deliver"]' \
            || { echo "FAIL: the backend module's methods are $methods"; exit 1; }
          if grep -aq "has no QString deliver" "$plugin"; then
            echo "FAIL: ZcashWalletUiBackend has no deliver(), so every delivery is refused"; exit 1
          fi
          echo "PASS: the backend module hands deliveries to ZcashWalletUiBackend::deliver()"
          jq -e '[.provides[].intent] | contains(["zcash.wallet.unlock", "zcash.accounts.manage"])' \
            ${app}/lib/zcash_wallet_ui_backend/metadata.json > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide both intents"; exit 1; }
          jq -e '.provides | any(.intent == "zcash.accounts.manage" and .handoff == true)' \
            ${app}/lib/zcash_wallet_ui_backend/metadata.json > /dev/null \
            || { echo "FAIL: zcash.accounts.manage is not a hand-off in the backend's metadata.json"; exit 1; }
          echo "PASS: the backend's metadata.json provides zcash.wallet.unlock and zcash.accounts.manage"
          touch $out
        '';

      # zcash.wallet.unlock's bookkeeping (src/unlock_book.*), without Qt or Basecamp.
      unlockBook = system:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.runCommandCC "zcash-wallet-ui-unlock-book" { } ''
          $CXX -std=c++17 -Wall -Wextra -Werror -I${./src} ${./tests/unlock_book_test.cpp} ${./src/unlock_book.cpp} -o unlock-book
          ./unlock-book
          touch $out
        '';

      # The backend's slots and deliveries end to end, against a fake zcash_wallet_backend and
      # intents_module (tests/backend).
      backendTest = system:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.stdenv.mkDerivation {
          name = "zcash-wallet-ui-backend-test";
          src = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [ ./src ./tests/backend ];
          };
          nativeBuildInputs = [ pkgs.cmake pkgs.qt6.qtbase pkgs.qt6.qtremoteobjects ];
          buildInputs = [ pkgs.qt6.qtbase pkgs.qt6.qtremoteobjects pkgs.nlohmann_json ];
          dontWrapQtApps = true;
          cmakeDir = "../tests/backend";
          cmakeFlags = [ "-DLOGOS_SDK_INCLUDE=${logos-module-builder.inputs.logos-cpp-sdk}/cpp" ];
          doCheck = true;
          checkPhase = "QT_QPA_PLATFORM=offscreen ./backend_test";
          installPhase = "touch $out";
        };

      # What intents_module's replies to the backend's own asks mean (src/intent_replies.h).
      intentReplies = system:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.runCommandCC "zcash-wallet-ui-intent-replies" { } ''
          $CXX -std=c++17 -Wall -Wextra -Werror -I${./src} ${./tests/intent_replies_test.cpp} -o intent-replies
          ./intent-replies
          touch $out
        '';
    in
    module // {
      packages = builtins.mapAttrs (system: packages:
        if system == "x86_64-windows" then packages
        else packages // {
          intent-probe = probe.packages.${system}.install;
          ui-dev = uiDevWithDeps system packages.ui-dev;
        } // (if packages ? ui-dev-portable
              then { ui-dev-portable = uiDevPortableWithDeps system packages.ui-dev-portable; }
              else { })) module.packages;
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withDeps system apps)
        module.apps;
      checks = builtins.mapAttrs (system: checks:
        if system == "x86_64-windows" then checks else checks // {
          intent-provider = intentProvider system;
          unlock-book = unlockBook system;
          intent-replies = intentReplies system;
          backend = backendTest system;
        })
        module.checks;
    };
}
