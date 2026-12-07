# logos-zcash-wallet-ui

`zcash_wallet_ui`: the Zcash wallet app for Logos Basecamp, built on the Logos Design System.
It talks only to `zcash_wallet_backend`. Its C++ half runs as the core module
`zcash_wallet_ui_backend` (`"backend": "module"`), which only this app's view may call.
`zcash_wallet_backend` takes that backend as its custodian and approver; a release that still
names `zcash_wallet_ui` refuses it as `not authorized`.

- **Home:** the shielded balance (Ironwood and Sapling), transparent funds per address with a
  Shield action each, and Orchard funds that need moving to Ironwood. A transparent coin worth
  no more than the 0.00005 ZEC it costs to spend shows as too small to spend; the wallet
  library leaves it out of every balance, and Send's review warns before paying one.
- **Migration (ZIP 318):** Move privately plans the run; the review shows the amounts that
  become public, the fees, the transactions, the schedule and when the signed transfers expire.
  The password signs the whole run, and Home follows it with Pause, Resume and Cancel. Move now
  sends all of it in one transaction instead, which makes the whole amount public; it is
  reviewed and approved like a send.
- **Send:** the recipient is checked as you type. The review shows the fee, the pools spent
  and any amount that becomes public. The password approves it.
- **Receive:** a shielded Unified Address, and a transparent address that is replaced once
  it is paid, each with a QR code.
- **History**, with a run's migration transactions under one heading. Each row says what the
  transaction was for: an amount sent, sent to yourself, or shielded, with its fee, rather than
  only the balance change.
- **Settings:** wallets, password, recovery phrase, viewing key, and where the chain comes from.
- **Restore** takes the 24-word phrase one word to a numbered field, shown as typed so it can be
  checked against the paper; a phrase pasted into any field spreads over the rest. **Show
  recovery phrase** in Settings shows it in the same numbered fields, to be written down as it
  will be typed back. Both are the account kit's `PhraseGrid`, vendored in `qml/accountkit/` by
  `logos-account-kit/scripts/vendor.sh` at the commit in its `VERSION`; CI checks the copy
  against that commit.
- **Network picker** in the header, enabled only while no wallet is open; it shows the open
  wallet's network.
- **Node first, per network:** while the node module's `torUseChosen` is false for the active
  network, the Wallets screen shows "Set up Node for mainnet" with **Open Node**, and Create,
  Restore and Open wait: the first time each network is used. Node is the one place this is set,
  in the Bitcoin and Monero wallets' words. On that first visit it says the choice isn't saved
  yet and its button reads **Save**, which stores the checked Use Tor for (`set_tor_use`): a fresh
  install's Only what identifies you, or an existing install's routing, so a first save never
  weakens it. Picking another mode saves it at once. A refusal shows in the sheet, which stays
  open. An unlock another app asks for waits for it. It never shows over an open wallet, nor with
  a backend too old to have the setting.
- **Node** reads top to bottom as one choice, **Where the wallet gets Zcash's chain**, for the
  network it names. Each setting shows only while it can change something. While a wallet is open the
  sheet keeps its shape but is read-only: changes apply when a wallet opens.
  - **Your own node**, its benefits, costs and where payments go behind an "i", then where it
    runs. Picked from public sources, it preselects **In Logos**, which takes over at once when
    Zebra runs this network, or as soon as it does while the choice stays open:
    - **In Logos**: the Zebra node of the Zcash Zebra Node app, read over Logos IPC
      (`set_local_node`). It can be picked only while Zebra runs this network. Its state,
      height and peers show here, with **Open Zcash Zebra Node…** (`zcash.node.configure`) and
      the last check of its chain against a server. Zebra reaches its peers without Tor.
      **Sending payments**: **Through public servers, over Tor** (Recommended), where every
      request to those servers goes through Tor whatever Use Tor for says, or **Through your
      node**, where no server is contacted and Zebra's peers can tell this computer sent it
      (`set_local_sends`).
    - **At an address**: a lightwalletd you run elsewhere (`set_own_server`). Its address
      decides Tor: one on your network is reached directly, an onion address always through
      Tor, and any other has a **Reach it through Tor** switch, on by default. Use Tor for
      doesn't apply to it. The address is kept when you switch away. Once it is saved, and when
      the node module lists `own` in `localSendsFor`, the same **Sending payments** setting
      shows under it: **Through public servers, over Tor** (Recommended) or **Through your
      server**, where no public server is contacted. Without that field, your server sends them.
  - **Public sources**: **Servers picked for you** (the two operators' preset) or **Servers
    you choose** (the list, with **Use** switches, servers you add by address, such as
    `192.168.1.20` or `zebra.lan:9067`, and Remove). Then **Use Tor for**, with the same three
    options, each with what happens, pros and cons behind an "i", kept per network.
    - With Only what identifies you, blocks come straight from the servers, and lookups and
      sends go through Tor. With one operator in use, its notice says that operator sees both
      sides and could match them by timing.
    - With Everything, every https server you choose has its own **Tor** switch. Turning it off
      first says what that server would see, and a notice names every server reached without
      Tor.
    - With Everything or Nothing, servers from more than one operator check each other's
      blocks; with Only what identifies you, blocks come from one and lookups go to the other,
      as the info button explains. A
      notice asks for a second operator when only one is in use. Servers on your own network
      are reached directly; an onion service always goes through Tor, so Nothing leaves it off.
  - **Which Tor** shows in whichever branch uses Tor: **The Tor that comes with Logos**
    (`tor_module`), with its state and **Manage Tor…** (`tor.manage`), or **Your own Tor**, a
    `socks5h://` address such as `socks5h://127.0.0.1:9050`. If Tor is blocked or cannot start,
    a notice says why and what to do.
  - Servers are checked once a minute: an open wallet's network's, and with no wallet open,
    the network on show while this sheet is open. A server switched on reads "checking…" until
    its first check answers or fails.

Passwords, phrases and keys cross the `.rep` only as SLOT arguments and return values, never
as PROPs. CI checks that.

## Intents

The app provides `zcash.wallet.unlock`, an app's request to open a named wallet, and
`zcash.accounts.manage`, a hand-off where arriving is the request (Settings shows if a wallet is
open). Through `intents_module` the backend takes both (`deliver()`): manage is answered on
arrival; unlock with a wallet already open at once (`ok` if it is the one asked for), otherwise
it waits on screen in the open sheet and is answered when the open sent for it settles, or
`cancelled` when the sheet closes without one, or when a newer unlock replaces it on screen. An
unlock for the wallet whose open is already running is answered by that open, and one whose open
is running is not replaced. A request naming no wallet is a `bad_request`; one still on screen
when `intents_module` gives up on it (10 minutes) is dropped unanswered, and an open sheet stays as
a plain open, without the line saying another app asked. Both are answered only through
`intents_module`: an app asking on Basecamp's QML intent path gets no answer, and its request
times out. An answer whose call to `intents_module` gets no reply is sent again, up to three
tries. If `intents_module` restarts or goes away, its requests go with it: an unlock on screen comes
down unanswered, and one still being taken is dropped. When the app closes, every request it holds or is handed meanwhile is
answered `cancelled`, and an answer waiting for another try gets its last one. The close lasts
until every answer has settled, those already on their way included, but ends within 9 s, inside
the 10 s the host waits for it; a try sent during the close waits 2 s at most, and none starts
that couldn't settle by then. One handed over once the close is done is refused, as an answer could no longer
go out. An app that withdraws its unlock doesn't take it off the screen: `intents_module` doesn't
tell a provider yet
([logos-intents-module#14](https://github.com/logos-co/logos-intents-module/issues/14)), and the
wallet's answer is then dropped.

It asks for `zcash.node.configure` (Open Zcash Zebra Node…, with the network on screen) and
`tor.manage` (Manage Tor…) from the backend, through `intents_module` too, and the view says when
the app asked is not installed or the request did not go through. A newer ask withdraws the same
intent's earlier request, even one `intents_module` has not replied to yet, and closing the app
withdraws all of them. A request whose result can't be read (no reply after three tries, or
`intents_module` no longer knowing it) is withdrawn and ends as `failed`; one `intents_module`
held when it restarted or went away ends as `failed` too, as does one it was still replying to
when it went away for good.
A Zcash Zebra Node or Tor app that answers only on the QML path no longer answers these. CI fails
if the view's QML asks or answers an intent itself.

## Testing

```bash
nix run .#ui-tests      # tests/*.mjs in Basecamp's standalone mode, beside tests/fixtures/intent-probe,
                        # an app whose backend asks for this app's intents
nix build .#checks.<system>.intent-provider   # the backend module takes deliveries and provides both
nix build .#checks.<system>.unlock-book       # zcash.wallet.unlock's bookkeeping, without Qt
nix build .#checks.<system>.intent-replies    # what intents_module's replies to the backend's asks mean
nix build .#checks.<system>.backend           # the backend's slots and deliveries against a fake
                        # zcash_wallet_backend and intents_module (tests/backend)
qml -I <qt>/lib/qt-6/qml -I ../logos-design-system/src/qml ci/states.qml   # the view against a fake
                        # backend: first run, chain source, intents, and every screen at a phone's width
```

The runners hand Basecamp the wallet backend's own dependencies (`zcash_wallet_core_module`,
`zcash_node_module`, `tor_module`): the backend's flake publishes no `config`, so the builder
does not find them, and Basecamp would block the app as not installed. The portable runner
(`.#ui-dev-portable`) hands it their portable builds.

`src/qrcodegen.*` is Project Nayuki's QR Code generator (MIT License; notice in the files).

```bash
nix build .#lgx
```
