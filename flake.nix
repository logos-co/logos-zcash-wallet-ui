{
  description = "Logos eth_wallet_ui — Multi-chain EVM portfolio and explicit-chain sends.";

  inputs = {
    logos-module-builder.url = "github:logos-co/logos-module-builder";
    eth_rpc_module = {
      url = "github:logos-co/logos-evm-eth-rpc-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    token_list_module = {
      url = "github:logos-co/logos-evm-token-list-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    keystore_module = {
      url = "github:logos-co/logos-evm-keystore-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
    fee_module = {
      url = "github:logos-co/logos-evm-fee-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
      inputs.eth_rpc_module.follows = "eth_rpc_module";
    };
    evm_assets_module = {
      url = "github:logos-co/logos-evm-assets-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
      inputs.eth_rpc_module.follows = "eth_rpc_module";
    };
    # Every dependency builds against THIS module-builder. Without the follows each drags
    # its own, and a skewed generated ABI segfaults the module inside provider init.
    eth_wallet_backend = {
      url = "github:logos-co/logos-eth-wallet-backend";
      inputs.logos-module-builder.follows = "logos-module-builder";
      # One sender, one lidl: the backend sends through the same module this view hands an
      # app's transactions to, and two pins of it would generate two clients for one name.
      inputs.tx_sender_module.follows = "tx_sender_module";
      inputs.eth_rpc_module.follows = "eth_rpc_module";
      inputs.fee_module.follows = "fee_module";
      inputs.keystore_module.follows = "keystore_module";
      inputs.token_list_module.follows = "token_list_module";
      inputs.evm_assets_module.follows = "evm_assets_module";
    };
    tx_sender_module = {
      url = "github:logos-co/logos-evm-tx-sender-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
      inputs.eth_rpc_module.follows = "eth_rpc_module";
      inputs.fee_module.follows = "fee_module";
      # The sender asks the signer manager for approvals; one manager pin, the backend's.
      inputs.signer_manager_module.follows = "eth_wallet_backend/signer_manager_module";
    };
  };

  # mkLogosQmlModule, NOT mkLogosModule: the generic builder compiles the plugin but never
  # assembles the QML, so the .lgx step then fails with "view file not found in staged payload".
  outputs = inputs@{ logos-module-builder, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # The dependencies of eth_wallet_backend and tx_sender_module. Their flakes publish
      # `packages` only, no `config`, so the builder's runners never find them and Basecamp
      # blocks the app as "not installed"; they are handed to Basecamp here, as this lock pins
      # them. Remove once logos-eth-wallet-backend publishes its config.
      backendDeps = system:
        let lgx = input: input.packages.${system}.lgx;
        in builtins.concatStringsSep " " (map (d: "--dep-package ${d}") [
          "eth_rpc_module=${lgx inputs.eth_rpc_module}"
          "fee_module=${lgx inputs.fee_module}"
          "keystore_module=${lgx inputs.keystore_module}"
          "token_list_module=${lgx inputs.token_list_module}"
          "evm_assets_module=${lgx inputs.evm_assets_module}"
          "signer_manager_module=${lgx inputs.eth_wallet_backend.inputs.signer_manager_module}"
        ]);

      # The runners with those dependencies.
      withDeps = system: apps:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          wrap = name: program: extra: "${pkgs.writeShellScript name ''
            exec ${program} ${extra} ${backendDeps system} "$@"
          ''}";
        in apps // {
          default = apps.default // { program = wrap "eth-wallet-ui" apps.default.program ""; };
          ui-tests = apps.ui-tests // { program = wrap "eth-wallet-ui-tests" apps.ui-tests.program ""; };
        };
      uiDevWithDeps = system: ui-dev:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.writeShellScriptBin "run-logos-standalone-ui" ''
          exec ${ui-dev}/bin/run-logos-standalone-ui ${backendDeps system} "$@"
        '';
    in
    module // {
      packages = builtins.mapAttrs (system: packages:
        if system == "x86_64-windows" then packages
        else packages // { ui-dev = uiDevWithDeps system packages.ui-dev; }) module.packages;
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withDeps system apps)
        module.apps;
    };
}
