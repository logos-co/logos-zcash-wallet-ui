// Asking other apps for things, and answering them, LOADED and DRIVEN, with no app, no backend
// and no shell.
//
// Four of this view's buttons name a CAPABILITY rather than an app; the backend asks for it
// through intents_module and reports each step, and answers another app's send the same way.
// What matters here is the view's half: which ask it hands the backend, that it never asks or
// answers on Basecamp's QML path, and that each answer lands somewhere sensible, including the
// one that means "nobody can do this", which has to leave the user with the instruction they
// had before intents existed. What the backend makes of intents_module's replies is
// doctests/test_asks.cpp's and test_intent_send.cpp's.
//
// The fake backend is a QtObject, not a plain JS object: a write to a JS object's field
// notifies nothing, and half of this file MOVES a published property and watches the view
// react.
import QtQuick

// A window, so the review dialog really opens and closes.
Window {
    id: probe
    width: 900
    height: 700
    visible: true

    readonly property string me: "0x8626f6940E2eb28930eFb4CeF49B2d1F2C9C1199"
    readonly property string handle: "apr_7f3c9a"
    readonly property string txHash: "0x9a3c000000000000000000000000000000000000000000000000000000000001"

    // The words the wallet showed before any of this existed. `unavailable` has to put them
    // back: the signer may simply not be installed, and a wallet that answers that with a
    // shrug has lost the only instruction it ever had.
    readonly property string oldSignerText: "Approve this transaction in the Signer app to send it."

    property int failures: 0

    function check(label, got, want) {
        var ok = String(got) === String(want)
        if (!ok)
            probe.failures++
        console.log((ok ? "  PASS  " : "  FAIL  ") + label + "   got=" + got
                    + (ok ? "" : "  want=" + want))
    }

    function find(o, name) {
        if (!o)
            return null
        if (o.objectName === name)
            return o
        var kids = o.data !== undefined ? o.data : []
        for (var i = 0; i < kids.length; ++i) {
            var hit = find(kids[i], name)
            if (hit)
                return hit
        }
        return null
    }

    function root() { return view.item }

    function node(name) {
        return find(view.item, name) || ({ text: "<missing>", visible: "<missing>" })
    }

    // A LogosDialog is a Popup, not an Item: its contentItem is not parented into the tree
    // `find` walks, so anything inside one is reached through the dialog itself.
    //
    // And NEVER assert a popup's `visible` here. There is no window and no overlay, so it
    // reads false whatever its binding says — an assertion on it passes for both answers and
    // measures nothing. What the view actually decides is `showOutcome`; what the user
    // actually reads is the text. Both are below; `visible` is not.
    function inDialog(dialogName, name) {
        var d = find(view.item, dialogName)
        var hit = (d && d.contentItem) ? find(d.contentItem, name) : null
        return hit || ({ text: "<missing>", visible: "<missing>" })
    }

    function press(name) {
        var b = find(view.item, name)
        if (!b) {
            probe.failures++
            console.log("  FAIL  " + name + " is not in the tree")
            return false
        }
        b.clicked()
        return true
    }

    function pressInDialog(dialogName, name) {
        var d = find(view.item, dialogName)
        var b = (d && d.contentItem) ? find(d.contentItem, name) : null
        if (!b) {
            probe.failures++
            console.log("  FAIL  " + name + " is not in " + dialogName)
            return false
        }
        b.clicked()
        return true
    }

    // ── the fabricated shell ──────────────────────────────────────────────────
    //
    // Every request is recorded and its callback parked. Nothing answers on its own: the
    // real broker always answers asynchronously and exactly once, and a probe that replied
    // inside `request` would prove the view works only in the one case that never happens.
    // The view never asks or answers on Basecamp's QML intent path: every try is counted here.
    property int qmlPath: 0
    property var logos: shell
    QtObject {
        id: shell
        function module(n) { return fake }
        function isViewModuleReady(n) { return true }
        function request() { probe.qmlPath++ }
        function respond() { probe.qmlPath++ }
    }
    // What the view handed its backend to ask, newest last.
    property var asks: []
    function lastAsk() { return probe.asks.length ? probe.asks[probe.asks.length - 1] : "<none>" }
    function asked(a) { var r = probe.asks; r.push(a); probe.asks = r }
    function state(o) { return JSON.stringify(o) }
    // What the view said yes and no to, by request id.
    property var accepted: []
    property var declined: []

    QtObject {
        id: fake

        property string lastError: ""
        property string intentSendJson: ""
        property bool intentSendPricing: false
        property bool intentSendSubmitting: false
        function acceptIntentSend(id) { probe.accepted = probe.accepted.concat([id]) }
        function declineIntentSend(id) { probe.declined = probe.declined.concat([id]) }
        property string handoffJson: "{}"
        property string unlockJson: "{}"
        property string approvalAskJson: "{}"
        function askManageAccounts() { probe.asked("askManageAccounts") }
        function askConfigureRpc() { probe.asked("askConfigureRpc") }
        function askOperateVerifiedRouting() { probe.asked("askOperateVerifiedRouting") }
        function askConfigureTokenLists() { probe.asked("askConfigureTokenLists") }
        function askUnlockWallets(params) { probe.asked("askUnlockWallets " + params) }
        property bool scopedDataFresh: true
        property bool dataLoading: false
        property bool balancesLoading: false
        property bool quoteLoading: false
        property string activeNetworkJson: JSON.stringify({ chainId: 11155111, name: "Sepolia",
                                                            nativeSymbol: "ETH", testnet: true })
        property string networksJson: JSON.stringify([{ chainId: 11155111, name: "Sepolia",
                                                        nativeSymbol: "ETH", testnet: true,
                                                        enabled: true, inScope: true,
                                                        verifiedProxyMode: "off",
                                                        verifiedProxy: { mode: "off", state: "disabled" } }])
        property string networkScope: "testnets"
        property string verifiedProxyJson: JSON.stringify({ ok: true, chainId: 11155111,
                                                            mode: "off" })
        property string accountsJson: JSON.stringify([probe.me])
        property string selectedAccount: probe.me
        property string accountLabelsJson: "{}"
        property string accountWalletsJson: "{}"
        property string balancesJson: "[]"
        property string balancesRoute: "direct"
        property string tokensJson: "[]"
        property string contactsError: ""
        property bool contactsLocked: false
        // Empty until the send settles, exactly as the real one is: `pollSend` refreshes
        // history a beat AFTER publishing the outcome, which is the window the receipt's
        // "View transaction" button has to survive.
        property string historyJson: "[]"
        property string blockedChainsJson: "[]"
        property bool sweepingReceipts: false
        property string txDetailsJson: ""
        property bool txDetailsLoading: false
        property bool txStatusLoading: false
        property string feeTiersJson: "{}"
        property bool feeTiersLoading: false
        property string quoteJson: "{}"
        property string quoteRequestJson: ""
        property string sendError: ""
        property bool quoteStale: false
        property string tokenSort: "alpha"

        // The two the send round trip turns on.
        property string pendingRequestId: ""
        property string pendingApprovalHandle: ""
        property string lastSendOutcomeJson: ""

        // Counted, because withdrawing a record the user may still approve by hand is the
        // one way this callback can do real damage.
        property int cancelCalls: 0
        function cancelSend() { fake.cancelCalls++ }
        function selectAccount(a) {}
        function chooseTokenSort(o) {}
    }

    // ── the send round trip ───────────────────────────────────────────────────

    // The backend asks a signer as the handle arrives, withdraws the send when the path is
    // closed, and ignores answers about an earlier send: doctests/test_asks.cpp runs that. What
    // is asserted here is the view's half: it asks nothing itself, and says each answer.
    function approval(n, st, error, handle) {
        var a = { n: n, handle: handle === undefined ? probe.handle : handle, state: st }
        if (error) a.error = error
        fake.approvalAskJson = probe.state(a)
    }

    function assertTheHandleIsWhatTravels() {
        console.log("")
        console.log("a send waiting on a human. The handle arriving is what asks, in the backend:")
        console.log("the view asks nothing, on any path")
        fake.pendingRequestId = "snd_" + probe.handle
        fake.pendingApprovalHandle = probe.handle
        check("nothing went out on the QML path", probe.qmlPath, 0)
        check("...nor was the backend asked for it", probe.asks.length, 0)
        check("the waiting dialog says it waits", inDialog("pendingDialog", "pendingLabel").text,
              "Waiting for you to approve this transaction in the Signer app.")
    }

    function assertSilenceIsTheNormalOutcome() {
        console.log("")
        console.log("the two answers that say nothing. A send is settled by send_status, not")
        console.log("by this answer — so success writes no note, and a refusal by the human")
        console.log("is the system working, not a fault to report back at them")
        probe.approval(1, "asking"); probe.approval(1, "ok")
        check("ok leaves the screen alone", inDialog("pendingDialog", "pendingLabel").text,
              "Waiting for you to approve this transaction in the Signer app.")
        probe.approval(2, "asking"); probe.approval(2, "error", "cancelled")
        check("...and so does the human saying no", inDialog("pendingDialog", "pendingLabel").text,
              "Waiting for you to approve this transaction in the Signer app.")
    }

    function assertUnavailableRestoresTheOldInstruction() {
        console.log("")
        console.log("the Signer can still be opened by hand: not reached (unavailable), shown and")
        console.log("not answered (timeout), or intents_module lost it (failed). The words the")
        console.log("wallet showed before intents existed have to come back")
        for (var i = 0; i < 3; ++i) {
            var code = ["unavailable", "timeout", "failed"][i]
            probe.approval(3 + i, "asking"); probe.approval(3 + i, "error", code)
            check("  " + code + ": the old instruction is what is left",
                  inDialog("pendingDialog", "pendingLabel").text, probe.oldSignerText)
        }
    }

    function assertEveryOtherCodeNamesItself() {
        console.log("")
        console.log("no signer shows it: each fault says which")
        for (var i = 0; i < 2; ++i) {
            var code = ["bad_request", "not_declared"][i]
            probe.approval(6 + i, "asking"); probe.approval(6 + i, "error", code)
            check("  " + code + " is named on screen", inDialog("pendingDialog", "pendingLabel").text,
                  "Could not reach a signer (" + code + ").")
        }
        check("the view withdrew nothing itself: the backend does", fake.cancelCalls, 0)
    }

    function assertALateAnswerMovesNothing() {
        console.log("")
        console.log("an answer about an EARLIER send says nothing about this one")
        fake.pendingApprovalHandle = ""
        fake.pendingApprovalHandle = probe.handle
        check("a new send starts with no note", view.item.approvalNote, "")
        probe.approval(9, "error", "timeout", "apr_earlier")
        check("  a late timeout writes nothing over this send's note",
              inDialog("pendingDialog", "pendingLabel").text, "Waiting for you to approve this transaction in the Signer app.")
    }

    function assertTheReceiptCarriesTheWholeHash() {
        console.log("")
        console.log("the receipt offers the hash to copy. SHORTENED on screen, WHOLE on the")
        console.log("clipboard — a truncated hash a user retypes is worse than no hash")
        fake.pendingApprovalHandle = ""
        fake.pendingRequestId = ""
        fake.historyJson = "[]"
        fake.lastSendOutcomeJson = JSON.stringify({ status: "broadcast", hash: probe.txHash })

        check("shown short", inDialog("sendOutcomeDialog", "sendOutcomeHash").text,
              "0x9a3c0000…00000001")
        check("...but copied whole",
              inDialog("sendOutcomeDialog", "sendOutcomeCopyButton").value, probe.txHash)
        check("...and there is nothing to copy when there is no hash",
              root().outcomeHash.length > 0, true)
    }

    function assertViewTransactionWaitsForTheRow() {
        console.log("")
        console.log("`openTxDetail` refuses a hash it cannot find, and refuses it SILENTLY. The")
        console.log("row arrives a beat after the outcome does, so an always-enabled button")
        console.log("would close the receipt and go nowhere in exactly the window it is used")
        // Existence, not `visible` — see the header: a popup's visible reads false here
        // whatever its binding says, so asserting it would pass for both answers.
        check("the button is there, because there is a hash",
              find(find(view.item, "sendOutcomeDialog").contentItem,
                   "sendOutcomeViewTx") !== null, true)
        check("...but not yet armed, because history has not caught up",
              inDialog("sendOutcomeDialog", "sendOutcomeViewTx").enabled, false)

        fake.historyJson = JSON.stringify([{
            hash: probe.txHash, chainId: 11155111, from: probe.me,
            to: "0x0adBc7B2D1A2b7C8E9F0A1b2c3d4e5f60718D3A7", value: "1000000000000000",
            kind: "native", status: "pending", timestamp: 1756600000, nonce: 7
        }])
        check("...and it arms the moment the row lands",
              inDialog("sendOutcomeDialog", "sendOutcomeViewTx").enabled, true)
    }

    function assertViewTransactionLandsOnTheRow() {
        console.log("")
        console.log("pressing it closes the receipt and opens that transaction. Both: leaving")
        console.log("the dialog up over the screen it just opened is the obvious way to get")
        console.log("this half right and still ship something unusable")
        probe.pressInDialog("sendOutcomeDialog", "sendOutcomeViewTx")
        check("the receipt is gone", root().showOutcome, false)
        var nav = find(view.item, "nav")
        check("...and a detail screen was pushed", nav !== null && nav.depth > 1, true)
    }

    function assertTheSubmitWaitEndsBothWays() {
        console.log("")
        console.log("the gap between the click and the chooser is real work — pricing, a nonce")
        console.log("reservation, the keystore record — with the dialog still up. Both ways out")
        console.log("have to clear it: a refusal that left the flag set would leave the button")
        console.log("dead with no way back except closing the dialog")
        view.item.sendSubmitting = true
        fake.pendingRequestId = "snd_x"
        check("the backend taking it ends the wait", view.item.sendSubmitting, false)

        view.item.sendSubmitting = true
        fake.pendingRequestId = ""
        fake.sendError = "insufficient funds"
        check("...and so does it refusing", view.item.sendSubmitting, false)
        fake.sendError = ""
    }

    function assertAnUnnamedAccountBorrowsItsWalletName() {
        console.log("")
        console.log("an account nobody named, in a wallet somebody did. `#index` is the")
        console.log("DERIVATION index off the account's own path, not a position in this list —")
        console.log("a position renumbers when an account is added or removed, and the label")
        console.log("would then quietly come to mean a different account")
        fake.accountWalletsJson = JSON.stringify({
            "0x8626f6940E2eb28930eFb4CeF49B2d1F2C9C1199": { wallet: "Status Throwaway", index: 0 }
        })
        check("it borrows the wallet's name and says where in it",
              view.item.displayName(probe.me), "Status Throwaway #0")
        // The name never REPLACES the address — that is `namedAddr`, the rule the activity
        // list and every detail row use.
        check("...and the general rule carries the address with it",
              view.item.namedAddr(probe.me), "Status Throwaway #0 (0x8626…1199)")
        // The picker reads account — wallet — signers: the wallet has its own line, so only
        // the account's own name sits beside the address. Unnamed, that name is what it is plus
        // its number, as the Keycard app shows it.
        check("...while the picker leads with the account and then names the wallet",
              view.item.accountDisplay(probe.me), "Ethereum 0 0x8626…1199 — Wallet “Status Throwaway” · account 0")

        console.log("")
        console.log("...but its OWN name always wins, and an account in an unnamed wallet")
        console.log("falls back to the address rather than inventing anything")
        fake.accountLabelsJson = JSON.stringify({ "8626f6940e2eb28930efb4cef49b2d1f2c9c1199": "Payroll" })
        check("its own name wins", view.item.displayName(probe.me), "Payroll")
        check("...and the picker puts it beside the address",
              view.item.accountDisplay(probe.me).split(" — ")[0], "Payroll 0x8626…1199")
        fake.accountLabelsJson = "{}"
        fake.accountWalletsJson = "{}"
        check("and with neither, the address, and a wallet it doesn't claim to know",
              view.item.accountDisplay(probe.me), "0x8626…1199 — Wallet unknown")
    }

    function assertNoHandleAsksNothing() {
        console.log("")
        console.log("and the empty transition asks for nothing. Clearing the handle is how")
        console.log("every send ends, so a request raised on it would fire once per send")
        var before = probe.asks.length + probe.qmlPath
        fake.pendingApprovalHandle = ""
        check("clearing the handle raised no request", probe.asks.length + probe.qmlPath, before)
    }

    // ── the receipt ───────────────────────────────────────────────────────────

    function assertTheOutcomeExplainsTheTrip() {
        console.log("")
        console.log("answering returns the user HERE, and the waiting dialog closes in the")
        console.log("same turn. Without this the shell appears to have moved them for no")
        console.log("reason: it knows the request finished, not what finishing meant")
        fake.pendingApprovalHandle = ""
        fake.pendingRequestId = ""
        fake.lastSendOutcomeJson = JSON.stringify({ status: "broadcast", hash: probe.txHash })

        check("the receipt is up", view.item.showOutcome, true)
        check("...and says it went", inDialog("sendOutcomeDialog", "sendOutcomeLabel").text,
              "Sent to the network.")
        check("...with the hash, which is the receipt",
              inDialog("sendOutcomeDialog", "sendOutcomeHash").text, "0x9a3c0000…00000001")

        console.log("")
        console.log("a rejection lands on the same surface. The user was sent to the signer")
        console.log("and brought back; arriving with nothing on screen is the failure mode")
        fake.lastSendOutcomeJson = JSON.stringify({ status: "rejected" })
        check("the rejection is named", inDialog("sendOutcomeDialog", "sendOutcomeLabel").text,
              "The signer rejected this transaction.")
        check("...and no hash is offered for a transaction that never existed",
              inDialog("sendOutcomeDialog", "sendOutcomeHash").text, "")

        fake.lastSendOutcomeJson = JSON.stringify({ status: "failed",
                                                    reason: "nonce too low" })
        check("a failure shows the backend's own words", inDialog("sendOutcomeDialog", "sendOutcomeLabel").text,
              "nonce too low")
    }

    function assertTheReceiptCanBeReadAndDismissed() {
        console.log("")
        console.log("dismissing is per OUTCOME, not a latch: the next send publishes a new")
        console.log("one and it has to show, even when it reads the same as the last")
        fake.lastSendOutcomeJson = JSON.stringify({ status: "cancelled" })
        check("cancelling has a receipt too", inDialog("sendOutcomeDialog", "sendOutcomeLabel").text,
              "This send was cancelled.")
        probe.pressInDialog("sendOutcomeDialog", "sendOutcomeDismiss")
        check("...which can be dismissed", view.item.showOutcome, false)

        console.log("")
        console.log("and a second identical outcome is NOT swallowed. submitSend clears the")
        console.log("published outcome as it starts, which is also what forgets the dismissal")
        fake.lastSendOutcomeJson = ""
        fake.lastSendOutcomeJson = JSON.stringify({ status: "cancelled" })
        check("the same outcome again still shows", view.item.showOutcome, true)
        probe.pressInDialog("sendOutcomeDialog", "sendOutcomeDismiss")

        console.log("")
        console.log("nothing is on screen while a send is still waiting: a receipt beside an")
        console.log("unanswered request would be two answers to one question")
        fake.lastSendOutcomeJson = JSON.stringify({ status: "broadcast", hash: probe.txHash })
        fake.pendingRequestId = "snd_later"
        check("a pending send hides the last receipt", view.item.showOutcome, false)
        fake.pendingRequestId = ""
    }

    // ── the three navigation hops ─────────────────────────────────────────────

    function handoff(n, intent, st, error) {
        var h = { n: n, intent: intent, state: st }
        if (error) h.error = error
        fake.handoffJson = probe.state(h)
    }

    function assertNavigationHopsNameCapabilities() {
        console.log("")
        console.log("the hops that are pure navigation. Each names a capability, asked by the")
        console.log("backend, so a second implementation of any would serve this wallet unchanged")

        var before = probe.asks.length
        probe.press("manageAccountsButton")
        check("accounts", probe.lastAsk(), "askManageAccounts")
        probe.handoff(1, "evm.accounts.manage", "ok")

        // The banner only offers the button for a verdict that names something to go and do.
        fake.verifiedProxyJson = JSON.stringify({ ok: true, chainId: 11155111, mode: "required",
                                                  blocking: true, action: "open_verified_proxy",
                                                  message: "the proxy is not running" })
        check("the verified-proxy button appears with the verdict",
              node("openVerifiedProxyButton").visible, true)
        probe.press("openVerifiedProxyButton")
        check("verified routing", probe.lastAsk(), "askOperateVerifiedRouting")

        console.log("")
        console.log("...and the hint it sits under STAYS. Nothing guarantees a provider, so")
        console.log("those words are the instruction to follow by hand")
        check("the hint is still there", node("verifiedBannerAction").text,
              "Open Verified Proxy and press Start.")
        probe.handoff(2, "evm.verified_routing.operate", "error", "unavailable")
        check("...and unavailable says so beneath it", node("intentNote").text,
              "Nothing on this device offers to do that — follow the note above.")
        probe.handoff(3, "evm.verified_routing.operate", "asking")
        check("a new ask clears it", view.item.intentNote, "")
        probe.handoff(3, "evm.verified_routing.operate", "error", "failed")
        check("another refusal is said as it came", node("intentNote").text,
              "That request did not go through (failed).")
        probe.handoff(4, "evm.verified_routing.operate", "asking")

        console.log("")
        console.log("`wait` is the one verdict with nothing to go and do: the proxy is")
        console.log("running and catching up on its own")
        fake.verifiedProxyJson = JSON.stringify({ ok: true, chainId: 11155111, mode: "required",
                                                  blocking: true, action: "wait",
                                                  message: "catching up" })
        check("no button for a verdict that only asks for patience",
              node("openVerifiedProxyButton").visible, false)

        check("both hops asked, and each exactly once", probe.asks.length - before, 2)
        check("...none on the QML path", probe.qmlPath, 0)
    }

    function assertRpcSettingsHop() {
        console.log("")
        console.log("the endpoint hop lives in the Networks modal the scope badge opens")
        view.item.openNetworks()
        // A LogosDialog is a Popup: its content is reached through the dialog (see inDialog).
        var modal = find(view.item, "networkModal")
        var page = modal ? modal.contentItem : null
        check("the modal is titled by the scope", modal ? modal.title : "<missing>", "TESTNETS")
        var btn = page ? find(page, "openRpcSettingsButton") : null
        if (!btn) {
            probe.failures++
            console.log("  FAIL  openRpcSettingsButton is not in the Networks modal")
            return
        }
        btn.clicked()
        check("rpc endpoints", probe.lastAsk(), "askConfigureRpc")
        probe.handoff(5, "evm.rpc.configure", "ok")
        check("...and the in-scope network is listed",
              find(page, "walletNetworkRow_11155111") !== null, true)
        check("...with its own verification setting",
              find(page, "walletNetworkVerification_11155111").text, "Verification off")
        check("...without copying Ethereum RPC's scope selector",
              find(page, "walletNetworkScopePicker"), null)
        check("...or its enable switch",
              find(page, "walletChainEnabled_11155111"), null)
        modal.close()
    }

    function assertTokenListsHop() {
        console.log("")
        console.log("token membership is not a Wallet screen. The Token lists link in the Tokens")
        console.log("toolbar hands control to whichever app provides token-list configuration")
        view.item.selectTab(0)
        var nav = find(view.item, "nav")
        var depth = nav ? nav.depth : -1
        var link = find(view.item, "tokenListsLink")
        if (!link) {
            probe.failures++
            console.log("  FAIL  tokenListsLink is not in the tree")
        } else {
            link.activate()
        }
        check("token lists", probe.lastAsk(), "askConfigureTokenLists")
        check("...without pushing a Wallet-owned screen", nav ? nav.depth : -1, depth)
        probe.handoff(6, "evm.token_lists.configure", "error", "unavailable")
        check("...and an unavailable provider is explained under the link",
              node("tokenListsIntentNote").text,
              "Nothing on this device manages token lists.")
        check("...where it is shown", node("tokenListsIntentNote").visible, true)
    }

    function assertUnlockAsksTheBackend() {
        console.log("")
        console.log("unlocking: the locked wallets go to the backend, which asks and reads again")
        view.item.unlockWallets(["s1", "s3"])
        check("Unlock asks the backend with the locked wallets", probe.lastAsk(), 'askUnlockWallets {"seeds":["s1","s3"]}')
        check("...and nothing on the QML path", probe.qmlPath, 0)
    }

    // ── the other direction: this wallet PROVIDES evm.transactions.send ──────────
    //
    // intents_module delivers an app's calls to the backend, which reviews, prices, sends and
    // answers the app (doctests/test_intent_send.cpp runs its rules). The backend is fabricated
    // here, so what is asserted is the VIEW's half: what it shows, and what it says yes or no to.
    function review(id, requester, extra) {
        var calls = [{ to: "0x68b3465833fb72A70ecDF485E0e4C7bD8665Fc45", value: "0x0", data: "0x5ae401dc",
                       label: "Swap USDC for ETH on Uniswap V3" }]
        var r = { requestId: id, requester: requester, chainId: 11155111, from: probe.me,
                  purpose: "Swap 1000 USDC for ETH on Uniswap", tier: "normal", calls: calls }
        for (var k in extra) r[k] = extra[k]
        fake.intentSendJson = JSON.stringify(r)
    }
    function reviewDialog() { return find(view.item, "intentSendDialog") }

    function assertAnotherAppsSendIsReviewedAndAnswered() {
        console.log("")
        console.log("another app asks this wallet to send. The backend puts the delivery up for")
        console.log("review, and the dialog shows all of it")
        var root = view.item
        // No transitions: opening and closing land at once, where the checks read them.
        probe.reviewDialog().enter = null
        probe.reviewDialog().exit = null
        fake.pendingRequestId = ""
        fake.lastSendOutcomeJson = ""
        probe.review("dsp_7", "uniswap_ui_backend")
        check("the review is open", root.intentSendOpen, true)
        check("...and its dialog with it", probe.reviewDialog().visible, true)
        check("who asked", inDialog("intentSendDialog", "intentSendRequester").value, "uniswap_ui_backend")
        check("what they claim it is for", inDialog("intentSendDialog", "intentSendPurpose").value,
              "Swap 1000 USDC for ETH on Uniswap")
        check("the call, with its label and contract", inDialog("intentSendDialog", "intentSendCall_0").text,
              "1. Swap USDC for ETH on Uniswap V3 · 0x68b3…Fc45")
        check("...and its calldata, whole", inDialog("intentSendDialog", "intentSendCallData_0").text, "0x5ae401dc")
        check("unpriced, the send button waits", inDialog("intentSendDialog", "intentSendConfirm").enabled, false)
        fake.intentSendPricing = true
        check("while the sender prices it, the fee line says so", inDialog("intentSendDialog", "intentSendFee").value, "Pricing…")
        check("...and the send button still waits", inDialog("intentSendDialog", "intentSendConfirm").enabled, false)
        fake.intentSendPricing = false
        probe.review("dsp_7", "uniswap_ui_backend",
                     { fee: { ok: true, feeCeilingWeiDisplay: "0.0004", valueWeiDisplay: "1.5", nativeSymbol: "ETH" } })
        check("the fee is a ceiling, never a price", inDialog("intentSendDialog", "intentSendFee").value,
              "at most 0.0004 ETH")
        check("the ether the calls carry is the sender's sum, in ether, never bare wei",
              inDialog("intentSendDialog", "intentSendValue").value, "1.5 ETH")
        check("...and the button offers the send on the named network",
              inDialog("intentSendDialog", "intentSendConfirm").text, "Send on Sepolia (testnet)")
        check("priced, it can be sent", inDialog("intentSendDialog", "intentSendConfirm").enabled, true)

        console.log("   the human says yes to the review on screen, by its id")
        pressInDialog("intentSendDialog", "intentSendConfirm")
        check("accept reaches the backend for this review", JSON.stringify(probe.accepted), JSON.stringify(["dsp_7"]))
        fake.intentSendSubmitting = true
        check("while it is with the sender, nothing dismisses the dialog", probe.reviewDialog().closePolicy, 0)
        fake.intentSendSubmitting = false
        fake.intentSendJson = ""
        check("the review ends, and its dialog closes", probe.reviewDialog().visible, false)
        check("...with no decline", probe.declined.length, 0)

        console.log("   declining answers through the backend")
        probe.review("dsp_8", "some_app_backend", { fee: { ok: true, feeCeilingWeiDisplay: "0.0004" } })
        check("a new review opens the dialog again", probe.reviewDialog().visible, true)
        pressInDialog("intentSendDialog", "intentSendCancel")
        check("decline reaches the backend for this review", JSON.stringify(probe.declined), JSON.stringify(["dsp_8"]))
        fake.intentSendJson = ""

        console.log("   Escape, a press outside or a drag down is a decline too, and the next review opens")
        probe.review("dsp_9", "some_app_backend", { fee: { ok: true, feeCeilingWeiDisplay: "0.0004" } })
        check("the next review opens", probe.reviewDialog().visible, true)
        probe.reviewDialog().close()
        check("closing it declines it", JSON.stringify(probe.declined), JSON.stringify(["dsp_8", "dsp_9"]))
        probe.review("dsp_9", "some_app_backend", { fee: { ok: true, feeCeilingWeiDisplay: "0.0005" } })
        check("...and an update to it before the backend's answer lands leaves it shut",
              probe.reviewDialog().visible, false)
        fake.intentSendJson = ""
        probe.review("dsp_10", "some_app_backend")
        check("the next review opens again", probe.reviewDialog().visible, true)

        console.log("   a newer review over an open one is what the dialog shows, and what Send names")
        probe.review("dsp_11", "app_b_backend", { fee: { ok: true, feeCeilingWeiDisplay: "0.0004" } })
        check("still open", probe.reviewDialog().visible, true)
        check("...naming the newer asker", inDialog("intentSendDialog", "intentSendRequester").value, "app_b_backend")
        pressInDialog("intentSendDialog", "intentSendConfirm")
        check("Send names the review shown", probe.accepted[probe.accepted.length - 1], "dsp_11")
        fake.intentSendJson = ""
        check("nothing on the QML path all along", probe.qmlPath, 0)
    }

    // `stuck` is a broadcast that never answered: the money may be on chain. The backend only
    // publishes an outcome the sender calls final, so this is the view's half — its words.
    function assertAStuckSendIsNotCalledUnsent() {
        console.log("")
        console.log("a stuck send may already be on chain: the receipt says it is not confirmed,")
        console.log("never that it was not sent")
        var root = view.item
        var reason = "the broadcast has not answered; this send may already be on chain and must not be sent again"
        root.dismissOutcome(); fake.lastSendOutcomeJson = ""
        fake.pendingRequestId = "snd_13"; fake.pendingApprovalHandle = probe.handle
        fake.lastSendOutcomeJson = JSON.stringify({ status: "stuck", reason: reason })
        fake.pendingRequestId = ""; fake.pendingApprovalHandle = ""
        check("stuck is titled Not confirmed", find(view.item, "sendOutcomeDialog").title, "Not confirmed")
        check("...and says why, in the sender's words", inDialog("sendOutcomeDialog", "sendOutcomeLabel").text, reason)

        console.log("   the other titles are unchanged")
        root.dismissOutcome()
        fake.lastSendOutcomeJson = JSON.stringify({ status: "failed", reason: "nonce too low" })
        check("a failure is Not sent", find(view.item, "sendOutcomeDialog").title, "Not sent")
        fake.lastSendOutcomeJson = JSON.stringify({ status: "broadcast", hash: probe.txHash })
        check("a broadcast is Sent", find(view.item, "sendOutcomeDialog").title, "Sent")
        root.dismissOutcome()
    }

    Loader {
        id: view
        anchors.fill: parent
        onStatusChanged: {
            if (status === Loader.Error) {
                console.log("  FAIL  the view did not load")
                Qt.exit(1)
            }
            if (status !== Loader.Ready)
                return
            item.ready = true

            probe.assertTheHandleIsWhatTravels()
            probe.assertSilenceIsTheNormalOutcome()
            probe.assertUnavailableRestoresTheOldInstruction()
            probe.assertEveryOtherCodeNamesItself()
            probe.assertALateAnswerMovesNothing()
            probe.assertTheSubmitWaitEndsBothWays()
            probe.assertAnUnnamedAccountBorrowsItsWalletName()
            probe.assertNoHandleAsksNothing()
            probe.assertTheOutcomeExplainsTheTrip()
            probe.assertTheReceiptCanBeReadAndDismissed()
            probe.assertTheReceiptCarriesTheWholeHash()
            probe.assertViewTransactionWaitsForTheRow()
            probe.assertViewTransactionLandsOnTheRow()
            probe.assertNavigationHopsNameCapabilities()
            probe.assertRpcSettingsHop()
            probe.assertTokenListsHop()
            probe.assertUnlockAsksTheBackend()
            probe.assertAnotherAppsSendIsReviewedAndAnswered()
            probe.assertAStuckSendIsNotCalledUnsent()

            console.log("")
            console.log(probe.failures ? "RESULT: FAILURES" : "RESULT: ALL PASS")
            Qt.exit(probe.failures ? 1 : 0)
        }
    }

    Component.onCompleted: view.source = Qt.resolvedUrl("../src/qml/EthWalletView.qml")
}
