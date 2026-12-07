# Ethereum wallet UI

The Ethereum wallet is a portfolio over a device-wide chain scope, backed by the single
`eth_wallet_backend` composer. Tokens and Activity span every enabled chain in that scope;
Send uses an explicit UI-local chain picker. The composer itself has no active-chain setting.

Five sections keep daily work separate: Tokens, Send, Receive, Activity and Address book.
There is no Settings section: Networks is a modal opened from the scope badge, and Token
lists is a link in the Tokens toolbar. The content sits in a 560 px centred column, as in the
Keycard and Signer apps. The header always shows the selected account and portfolio scope. Send
always names the network that will receive the transaction, and every multi-chain token,
balance and activity row carries its own network label, as bold coloured text rather than a
bordered badge (the bordered badge is kept for the scope).

## Scope and refresh model

The scope badge in the header (MAINNETS, TESTNETS or MAINNETS + TESTNETS) opens the Networks
modal, titled by that scope. It lists the in-scope networks, each with its own verification
state, and hands off to Ethereum RPC ("Change network settings", the `evm.rpc.configure`
intent), which owns two registry facts:

- device scope: `mainnets`, `testnets`, or `both`;
- the enabled switch for each configured chain.

Changing either there refreshes the portfolio and chooses a valid local cursor if the old one
left scope. It does not write a global active chain. A registry generation witness prevents a
re-entrant, stale `list_networks` reply from overwriting a newer choice.

Balances arrive as per-chain results. A healthy chain remains visible when another is blocked
or unreadable; the failed chain gets an explicit row rather than being rendered as zero.
Activity is filtered by the same scope and each transaction retains its recorded `chainId`.
The Tokens toolbar can refresh balances on demand. It enters the same single-flight lane as
automatic token, account and network updates, so repeated requests coalesce instead of
starting concurrent portfolio reads.

Every asynchronous reply is checked against the account, chain and request it names before it
can reach the screen. Selection changes withdraw narrower data first, so a previous account or
chain is never shown under the new heading. Unknown values render as an em-dash, not zero or
an empty assertion.

## Assets and amounts

An asset is identified by `(chainId, contract)`, with a reserved native identity per chain.
A symbol is only a label: two contracts, or the same contract address on two chains, never
share UI identity. Token detail, ordering, Send selection and object names all use the
chain-aware key.

The UI does no amount scaling. Raw values, exact decimal strings and bounded display strings
come from the asset/composer layer. JavaScript numbers are never used for 256-bit amounts.
Sorting by balance means each asset's own exact token amount; it is not fiat-value sorting and
the UI does not contact a price service.

Token membership is device-wide and belongs to the Token Lists UI. The Token lists link in the
Tokens toolbar hands off through the `evm.token_lists.configure` intent, and says so under the
link when nothing on the device provides it; this UI does not search the catalogue or enable
and disable tokens itself. The toolbar stays with an empty list, for that link; its sort and
refresh controls show only with tokens to order. Changes announced by the composer refresh the
portfolio.

## Sending

Every wallet send includes `chainId`, `from`, `to`, an exact `amountUnits` or base-unit
`amount`, and an asset symbol/address. The selected chain must be enabled and in scope. The
backend resolves and builds the transfer through `evm_assets_module`, while
`tx_sender_module` owns fee checks, nonce reservation, approval and broadcast.

Backend refusals are shown beside the control or review that caused them. A
`verified_blocked` response remains a structured safety outcome; the UI does not turn it into
a generic transport failure.

A pending send is polled through `send_status` until the sender says `final`, and on nothing
else: a refusal that may yet pass is asked again, never taken as the end of the send. A
`stuck` broadcast — sent, never answered, possibly on chain — is titled "Not confirmed", not
"Not sent". Cancel is refused once the broadcast is claimed; the send then ends however the
poll says.

Send opens a review before the signer is asked: what leaves, to whom, on which network, the
most it can cost, the fee ceiling and the nonce, and the one transaction. Only its Confirm
submits, and a refusal stays on it beside its reason. Another app's request is reviewed in the
same dialog. The fee summary, the Advanced fields and the review come from
[logos-evm-tx-kit](https://github.com/logos-co/logos-evm-tx-kit), vendored in `src/qml/kit`;
CI checks the copy against the commit in `src/qml/kit/VERSION`. The fee tier picker on the Send
form is the app's own `src/qml/EthFeeTierPicker.qml`: Low / Market / Fast as a radio group (the
label selects too) rather than the kit's three buttons, until the kit takes that form.

A transaction's details ("Fetch block details") are matched to the row by its hash and, when the
reply names one, its account, but not by the network on screen: they are read on the row's own
chain, so a Sepolia send opened while another network is selected still gets them.

A nonce that holds up later sends is named above the tabs, one line per chain: the lowest
nonce still waiting, once it has waited three minutes with a later send queued behind it, or
has stalled on its own. A number the sender reserved and never sent (`strandedNonces`) counts
too, once a send has waited on it. For a transfer this wallet can rebuild from the row's
`meta`, "Resend with current fees" prices it again, pinned to that nonce, and opens it for
review; Resend sends it. The fees are the Market tier's, raised where needed to more than the
pending transaction's and at least 10% above it on both fields, the minimum a node needs to
accept a replacement. The receipt is re-read first, so a row that mined after the sender
stopped asking is not resent. Another app's call and a gap get a hint instead: replace it from
Send with the nonce under Advanced. A row whose nonce another transaction mined reads
"replaced": tx_sender settles it so itself, and for a sender that predates that status the
wallet sees it from another row at the same nonce.

The app provides the `evm.transactions.send` intent, through `intents_module` only: another
app's backend asks, and this app's backend, `eth_wallet_ui_backend`, takes the delivery and puts
it up for review. A request may name any enabled in-scope chain, even when it differs from the
wallet's current Send cursor. The review names that requested network and every call before the
signer sees it, and Send sends the review on screen, once it is priced. Out-of-scope chains and
inconsistent payloads are refused before approval. The app is answered once: `cancelled` when
the review is declined (Decline, Escape, a press outside or a drag down), and when the send is
final, `ok` with every hash for a broadcast, otherwise the sender's status word. An answer
carries only `intents_module`'s codes (`bad_request`, `cancelled`, `timeout`, `failed`; a
signer's rejection is `cancelled`, `busy` and `stuck` are `failed`), and a refusal reaches the
app with no data, so the reason is in the backend's log line. One review at a time: a newer
delivery ends the one on screen, whose app hears `cancelled`, except while that one's send is
being handed to the sender, when the newer one is refused as busy. `intents_module` answers an
app `timeout` ten minutes after the wallet took its request, so the wallet drops the review a
little before then and starts no send that could answer after it; a send still waiting on a
signer then is withdrawn. If `intents_module` restarts, its deliveries go with it: the review
comes down unanswered and a send made for one is withdrawn.

The app asks for six intents, from its backend through `intents_module` too:
`evm.signing.approve` (as soon as a send waits on a signer), `wallets.unlock`,
`evm.accounts.manage`, `evm.rpc.configure`, `evm.verified_routing.operate` and
`evm.token_lists.configure`. The view hands its backend what to ask and puts each answer in
words. Basecamp brings the Signer up only for an ask soon after a click in the wallet, and the
signer ask follows the send, so the waiting dialog always says to approve in the Signer app.
`bad_request` or `not_declared` from it means no signer will show the send, which is withdrawn
(unless it is already being broadcast); after `timeout` the Signer showed it and it stays
approvable there. If `intents_module` restarts, a request it held ends as `failed`. Neither direction uses Basecamp's
QML intent path, so an app still asking for a send from its view, or a provider still
answering only there, is not reached: release this app with the apps on the other side that
ask and answer through `intents_module`.

## Accounts and secrets

The UI holds no secret. It reads the signer manager's account inventory, labels and wallet
provenance through the composer. The selector checks for newly available accounts every
15 seconds and when opened, so opening Keycard later also discovers its saved accounts.
A failed discovery check retains the current list and selection. Passwords are handled only by `evm_signer_ui`; seed phrases
and imports belong only to `evm_keystore_ui`.

Receive encodes the selected EIP-55 address locally as a QR code. It includes no amount and
does not contact an explorer. No screen links account or transaction data to a third-party
explorer.

## Verification disclosure

`eth_rpc_module` labels balance replies with the route actually used. Only `verified` means
proof-backed, so the header says **Balances verified**, not a generic “Verified”. Forwarded
fee and receipt reads are disclosed where they appear. The selected-chain verdict is shown in
the header; failures belonging to other portfolio chains stay attached to those chain rows.

## Testing

The local tables execute the pure state transitions, scope guards, intent validation, who
hears what about another app's send and when its deadline falls, what the backend makes of
`intents_module`'s replies to its own asks, the send-status rule, the stuck-nonce rule and its replacement pricing, token identity, sweep
behavior and QR encoder:

```bash
./doctests/run_tables.sh
python3 doctests/assert_ui.py --grep-only
```

View probes run automatically when a Qt Quick runtime is available and otherwise skip with a
clear message. `probe_narrow_width.qml` loads the view at 290 px, what it gets in a 390 px
Basecamp window, and checks every screen fits, every dialog is a bottom sheet and every menu
and select is one in a phone-wide window, and that none is at 1180 px.
`doctests/eth-wallet-ui-e2e.test.yaml` builds the actual plugin and its seven
core modules, including `evm_assets_module`, then checks the empty-wallet UI through the QML
inspector.

`nix run .#ui-tests` runs `tests/*.mjs` in Basecamp: the backend as a core module, the
intents through `intents_module` both ways (with the probe app in `tests/fixtures/intent-probe`,
which asks for a send and provides what the wallet asks for), and the narrow width. Until
`logos-eth-wallet-backend` publishes its `config`, the flake hands Basecamp the backend's own
dependencies, which the builder cannot find.

## Build

```bash
nix build .#lgx-portable
nix build .#install
```

Icons in `src/qml/assets/` are local UI resources. The `metadata.json` icon is packaged for
host chrome and is a separate mechanism.

### Account selector origins

Account selectors show device → recovery source → account name and address. The
source comes from the signer manager's chosen provider, not an address-book label.
Keycard names and short card IDs survive disconnection; two remembered cards holding
the same key are both named. Keystore recovery sources use their verified local seed
link (or the legacy derivation group), with a saved group name when available. These
are public identifiers, never the recovery words. Imported keys/files explicitly say
that no phrase is recorded. Missing metadata is shown as unknown.

The account picker is [logos-account-kit](https://github.com/logos-co/logos-account-kit)'s
`CompactAccountPicker`, vendored in `src/qml/accountkit`, over the signer manager's roster
(`account_roster`). Closed, it is one line: the account's name and short address. It lists each
account once and never once per signer. A row has three lines:
- the account's name and address; an unnamed account is "Ethereum N", as the Keycard app names it;
- the wallet it comes from, by name and master fingerprint;
- every signer that holds it, as short tags: "Keystore", "Keycard", "Keycard Shell",
  "QR wallet". Green can sign now, grey is not connected. A device that isn't connected is left
  out while another signer can sign the account; with none connected, every holder shows, so
  the row still says which device to connect.

The address stays copyable, and the selection stays an address. An account the roster hasn't
listed yet shows by what this wallet knows of it. Renaming a device or a wallet can't change the
account selected for signing.

A locked wallet offers none of its accounts. Locked wallets are grouped by the device app that
unlocks them, from the signer manager's `kinds` in the backend's `signer_wallets()` (a Keycard
Shell folds into Keycard: both unlock in the Keycard app). Each group says how many of its
wallets are locked, names its app, and has its own Unlock, which raises `wallets.unlock` with
that group's seeds.

- While at least one account is usable, the groups sit at the foot of the picker's dropdown.
- While none is, there is nothing an account section could show, and the address book is sealed
  under a key the signer manager hands out only while a wallet is unlocked (it keeps nothing it
  read before). So the tabs are hidden, and the view is the header and one notice per device
  app with its Unlock. With no wallet at all, it says where accounts come from instead.
- Once a wallet unlocks, the sections come back on Tokens.

The address book adds in a sheet, from a full-width "Add address" button over the list or from
the empty state's own button. The sheet closes on the save's own reply: re-saving an address
under its existing name succeeds without changing the list. A refusal keeps it open, showing the
backend's reason.
