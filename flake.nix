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
    # contracts/intents.lidl, for the backend's modules().bind_intents(): the
    # file only, so nothing of intents_module is built or bundled.
    logos-intents-module = {
      url = "github:logos-co/logos-intents-module";
      inputs.logos-module-builder.follows = "logos-module-builder";
    };
  };

  # mkLogosQmlModule, NOT mkLogosModule: the generic builder compiles the plugin but never
  # assembles the QML, so the .lgx step then fails with "view file not found in staged payload".
  outputs = inputs@{ logos-module-builder, logos-intents-module, ... }:
    let
      module = logos-module-builder.lib.mkLogosQmlModule {
        src = ./.;
        configFile = ./metadata.json;
        flakeInputs = inputs;
      };

      # An app whose backend asks for evm.transactions.send through intents_module,
      # for tests/intents-module.mjs. Not shipped.
      probe = logos-module-builder.lib.mkLogosQmlModule {
        src = ./tests/fixtures/intent-probe;
        configFile = ./tests/fixtures/intent-probe/metadata.json;
        flakeInputs = { inherit logos-module-builder logos-intents-module; };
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

      # The runners with those dependencies: `nix run .#ui-tests` also opens the probe beside
      # the app. Requests open as they would for an app a person installed: only soon after a
      # click in the asking app's screen (Basecamp's `dev` counts these as bundled, which
      # open at once).
      withDeps = system: apps:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          wrap = name: program: extra: "${pkgs.writeShellScript name ''
            exec ${program} ${extra} ${backendDeps system} "$@"
          ''}";
        in apps // {
          default = apps.default // { program = wrap "eth-wallet-ui" apps.default.program ""; };
          ui-tests = {
            type = "app";
            program = wrap "eth-wallet-ui-tests" apps.ui-tests.program
              "--module ${probe.packages.${system}.install} --intents-attention interactive";
          };
        };
      uiDevWithDeps = system: ui-dev:
        let pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
        in pkgs.writeShellScriptBin "run-logos-standalone-ui" ''
          exec ${ui-dev}/bin/run-logos-standalone-ui ${backendDeps system} "$@"
        '';

      # evm.transactions.send through intents_module: the backend module takes deliveries
      # (the glue refuses them all when the backend class has no deliver()), and its own
      # metadata.json, which intents_module reads, provides the intent.
      intentProvider = system:
        let
          pkgs = logos-module-builder.inputs.nixpkgs.legacyPackages.${system};
          lm = logos-module-builder.inputs.logos-module.packages.${system}.default;
          app = module.packages.${system}.default;
          ext = if pkgs.stdenv.hostPlatform.isDarwin then "dylib" else "so";
        in pkgs.runCommand "eth-wallet-ui-intent-provider" { nativeBuildInputs = [ pkgs.jq lm ]; } ''
          set -euo pipefail
          plugin=${app}/lib/eth_wallet_ui_backend_plugin.${ext}
          methods=$(lm methods "$plugin" --json | jq -c '[.[].name]')
          test "$methods" = '["view_endpoint","deliver"]' \
            || { echo "FAIL: the backend module's methods are $methods"; exit 1; }
          if grep -aq "has no QString deliver" "$plugin"; then
            echo "FAIL: EthWalletUiBackend has no deliver(), so every delivery is refused"; exit 1
          fi
          echo "PASS: the backend module hands deliveries to EthWalletUiBackend::deliver()"
          jq -e '.provides | any(.intent == "evm.transactions.send")' \
            ${app}/lib/eth_wallet_ui_backend/metadata.json > /dev/null \
            || { echo "FAIL: the backend's metadata.json does not provide evm.transactions.send"; exit 1; }
          echo "PASS: the backend's metadata.json provides evm.transactions.send"
          touch $out
        '';
    in
    module // {
      packages = builtins.mapAttrs (system: packages:
        if system == "x86_64-windows" then packages
        else packages // {
          intent-probe = probe.packages.${system}.install;
          ui-dev = uiDevWithDeps system packages.ui-dev;
        }) module.packages;
      apps = builtins.mapAttrs (system: apps:
        if system == "x86_64-windows" || !(apps ? ui-tests) then apps else withDeps system apps)
        module.apps;
      checks = builtins.mapAttrs (system: checks:
        if system == "x86_64-windows" then checks else checks // { intent-provider = intentProvider system; })
        module.checks;
    };
}
