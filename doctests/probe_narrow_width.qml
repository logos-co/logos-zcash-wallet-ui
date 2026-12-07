// A phone's width, LOADED and DRIVEN, with no app, no backend and no shell.
//
// At 290 px, what the view gets in a 390 px Basecamp window beside its sidebar, every screen
// of the wallet is one column and nothing on it passes the view's right edge, or the edge of
// the bordered box it sits in. Every dialog is a sheet across the bottom, and every dropdown,
// menu and select in a phone-wide window is one too. Widened to 1180 px, the dialogs and
// menus are not sheets. The window is the view's own, as Basecamp gives each app one, and
// Theme.viewWidth follows it, as Basecamp's ThemeManager sets it.
//
// Not measured: the parts that are logos-evm-tx-kit's (the fee rows under Send, and the rows
// of the three review dialogs). Their value column has no fill width, so it passes the edge
// on a phone; that is the kit's to fix, at its pin in src/qml/kit/VERSION.
import QtQuick
import QtQuick.Controls
import Logos.Theme

Window {
    id: probe
    width: 290
    height: 844
    visible: true

    readonly property int phone: 290
    readonly property int desktop: 1180
    onWidthChanged: Theme.viewWidth = width
    Component.onCompleted: {
        Theme.viewWidth = width
        view.source = Qt.resolvedUrl("../src/qml/EthWalletView.qml")
    }

    readonly property string me: "0x8626f6940E2eb28930eFb4CeF49B2d1F2C9C1199"
    readonly property string other: "0x70997970C51812dc3A010C7d01b50e0d17dc79C8"
    readonly property string friend: "0x1234567890123456789012345678901234567890"
    readonly property string payee: "0x3C44CdDdB6a900fa2b585dd299e03d12FA4293BC"
    readonly property string weth: "0xfFf9976782d46CC05630D1f6eBAb18b2324d6B14"
    readonly property string usdc: "0x1c7D4B196Cb0C7B01d743Fbc6116a902379C7238"
    readonly property string router: "0x68b3465833fb72A70ecDF485E0e4C7bD8665Fc45"
    readonly property string h1: "0x9a3c000000000000000000000000000000000000000000000000000000000001"
    readonly property string h2: "0x9a3c000000000000000000000000000000000000000000000000000000000002"
    readonly property string h3: "0x9a3c000000000000000000000000000000000000000000000000000000000003"

    property int failures: 0
    function check(label, got, want) {
        var ok = String(got) === String(want)
        if (!ok)
            probe.failures++
        console.log((ok ? "  PASS  " : "  FAIL  ") + label + "   got=" + got + (ok ? "" : "  want=" + want))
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
    function v() { return view.item }
    function obj(name) { return find(view.item, name) }

    // The logos-evm-tx-kit parts, which this view places and does not lay out.
    readonly property var kitParts: ["sendFeeSummary"]

    // The outermost visible items whose right edge passes `top`'s, or the right edge of the
    // bordered box they sit in. A sideways scroller's content is its own.
    function pastTheEdge(top) {
        var out = []
        function one(it) {
            return String(it).replace(/\(0x.*$/, "").replace(/_QMLTYPE_\d+/, "").replace(/_QML_\d+/, "")
                   + (it.objectName ? " '" + it.objectName + "'" : "")
        }
        // The item, and the nearest named one it sits in.
        function name(it) {
            var p = it.parent
            while (p && !p.objectName)
                p = p.parent
            return one(it) + (p && p !== it ? " in " + one(p) : "")
        }
        function walk(it, limit, box) {
            if (!it || !it.visible || it.width <= 0 || probe.kitParts.indexOf(it.objectName) >= 0)
                return
            var right = it.mapToItem(null, 0, 0).x + it.width
            if (right > limit + 1) {
                out.push(name(it) + " to " + Math.round(right) + " past " + box + " at " + Math.round(limit))
                return
            }
            if (it.contentWidth !== undefined && it.flickableDirection !== undefined && it.contentWidth > it.width + 1)
                return
            // A tab bar fits its tabs itself: the design system's shares its width out, or
            // from DS f202b70 scrolls, which a bare qml cannot run (ItemSizing is C++).
            if (String(it).indexOf("LogosTabBar") === 0)
                return
            var bordered = it.border !== undefined && it.border.width > 0
            for (var i = 0; i < it.children.length; i++)
                walk(it.children[i], bordered ? right : limit, bordered ? name(it) : box)
        }
        walk(top, top.mapToItem(null, 0, 0).x + top.width, "the edge")
        return out
    }
    function fits(label, top) {
        var past = pastTheEdge(top)
        check(label, past.length ? past.join("; ") : "inside", "inside")
    }
    // A popup's own item: its contentItem's parent, which the overlay places.
    function popupItem(p) { return p.contentItem ? p.contentItem.parent : null }

    QtObject {
        id: fake
        property string lastError: ""
        property bool scopedDataFresh: true
        property bool dataLoading: false
        property bool balancesLoading: false
        property bool quoteLoading: false
        property bool feeTiersLoading: false
        property string activeNetworkJson: JSON.stringify({ chainId: 11155111, name: "Sepolia", nativeSymbol: "ETH",
                                                            testnet: true })
        property string networksJson: JSON.stringify([
            { chainId: 1, name: "Ethereum", nativeSymbol: "ETH", testnet: false, enabled: true, inScope: true,
              verifiedProxyMode: "required", verifiedProxy: { mode: "required", state: "ready", usable: true } },
            { chainId: 11155111, name: "Sepolia", nativeSymbol: "ETH", testnet: true, enabled: true, inScope: true,
              verifiedProxyMode: "off", verifiedProxy: { mode: "off", state: "disabled", usable: true } }])
        property string networkScope: "both"
        property string verifiedProxyJson: JSON.stringify({ ok: true, chainId: 11155111, mode: "off" })
        property string accountsJson: JSON.stringify([probe.me, probe.other])
        property string selectedAccount: probe.me
        property string accountLabelsJson: JSON.stringify({ "8626f6940e2eb28930efb4cef49b2d1f2c9c1199": "Main account" })
        property string accountWalletsJson: "{}"
        property string accountRosterJson: JSON.stringify([
            { key: probe.me.toLowerCase(), family: "evm", address: probe.me, wallet: "Everyday",
              holders: [{ signer: "evm_keystore_module", accountId: probe.me, kind: "keystore" }] },
            { key: probe.other.toLowerCase(), family: "evm", address: probe.other, wallet: "Travel card",
              holders: [{ signer: "keycard_shell_module", accountId: probe.other, kind: "keycard_shell" }] }])
        property string signerWalletsJson: JSON.stringify([
            { seed: "s1", name: "Everyday", locked: false, kinds: ["keystore"] },
            { seed: "s2", name: "Cold storage", locked: true, kinds: ["keycard"] }])
        property string contactsJson: JSON.stringify([
            { address: probe.friend, name: "Alice" },
            { address: probe.payee, name: "The landlord's account for the flat on Long Street" },
            { address: probe.router, name: "" }])
        property string contactsError: ""
        property bool contactsLocked: false
        property string balancesJson: JSON.stringify([
            { chainId: 1, network: "Ethereum", symbol: "ETH", native: true, display: "1.25", exact: "1.25" },
            { chainId: 11155111, network: "Sepolia", testnet: true, symbol: "ETH", native: true,
              display: "12.504312", exact: "12.504312000000000001" },
            { chainId: 11155111, network: "Sepolia", testnet: true, symbol: "USDC", address: probe.usdc,
              display: "1,250,000.5", exact: "1250000.5" }])
        property string balancesRoute: "verified"
        property string tokensJson: JSON.stringify([
            { chainId: 1, network: "Ethereum", symbol: "ETH", name: "Ether", decimals: 18, native: true, testnet: false },
            { chainId: 11155111, network: "Sepolia", symbol: "ETH", name: "Sepolia Ether", decimals: 18, native: true,
              testnet: true },
            { chainId: 11155111, network: "Sepolia", symbol: "USDC", name: "USD Coin", decimals: 6, address: probe.usdc,
              testnet: true }])
        property string tokenSort: "alpha"
        property string historyJson: JSON.stringify([
            { chainId: 11155111, hash: probe.h1, nonce: 31, status: "pending", timestamp: 1789824900, from: probe.me,
              to: probe.payee, label: "Send ETH", origin: "eth_wallet_backend", kind: "native",
              value: "100000000000000000", valueDisplay: "0.1", valueExact: "0.1", valueSymbol: "ETH",
              nativeSymbol: "ETH", gasLimit: 21000, gasPriceUnit: "gwei", feeCeilingWeiDisplay: "0.00004",
              feeCeilingWeiExact: "0.000042" },
            { chainId: 11155111, hash: probe.h2, nonce: 30, status: "confirmed", timestamp: 1789820000, from: probe.me,
              to: probe.router, kind: "call", value: "0", valueDisplay: "0", valueExact: "0", valueSymbol: "ETH",
              nativeSymbol: "ETH", label: "Swap 10 USDC for at least 0.0033 WETH", origin: "uniswap_ui",
              purpose: "Swap 10 USDC for WETH on Uniswap", leg: 1, legs: 2, blockNumber: 26011900, gasLimit: 210000,
              gasUsed: "143210", gasUsedPercent: 68, gasPriceUnit: "gwei", feeWeiDisplay: "0.00017",
              feeWeiExact: "0.000171852", feeCeilingWeiDisplay: "0.00042", feeCeilingWeiExact: "0.00042",
              txTo: probe.router, interactedWithDiffers: false, txInput: "0x5ae401dc" + "0".repeat(120) },
            { chainId: 11155111, hash: probe.h3, nonce: 29, status: "failed", timestamp: 1789700000, from: probe.me,
              to: probe.friend, kind: "erc20", token: probe.usdc, value: "250000000", valueSymbol: "USDC",
              valueDisplay: "250", valueExact: "250", nativeSymbol: "ETH", blockNumber: 26011000,
              txTo: probe.usdc, interactedWithDiffers: true, interactedWithSymbol: "USDC" }])
        property string blockedChainsJson: "[]"
        property bool sweepingReceipts: false
        property string blockedNoncesJson: "[]"
        property bool resendLoading: false
        property string resendReviewJson: ""
        property string txDetailsJson: ""
        property bool txDetailsLoading: false
        property bool txStatusLoading: false
        property string feeTiersJson: "{}"
        property string quoteJson: "{}"
        property string quoteRequestJson: ""
        property string sendError: ""
        property bool quoteStale: false
        property string pendingRequestId: ""
        property string pendingApprovalHandle: ""
        property string lastSendOutcomeJson: ""
        property string intentSendJson: ""
        property bool intentSendPricing: false
        function refresh() {}
        function refreshAccounts() {}
        function selectAccount(a) {}
        function selectChain(c) {}
        function quote(r) {}
        function setQuoteAutoRefresh(on) {}
        function submitSend(r) {}
        function cancelSend() {}
        function refreshTxStatus(h) {}
        function resendBlockedNonce(c) {}
        function dismissResend() {}
        function fetchTxDetails(h) {}
        function refreshVerifiedProxy() {}
        function refreshPending() {}
        property bool intentSendSubmitting: false
        property string handoffJson: "{}"
        property string unlockJson: "{}"
        property string approvalAskJson: "{}"
        function acceptIntentSend(id) {}
        function declineIntentSend(id) {}
        function askManageAccounts() {}
        function askConfigureRpc() {}
        function askOperateVerifiedRouting() {}
        function askConfigureTokenLists() {}
        function askUnlockWallets(p) {}
        function chooseTokenSort(o) {}
        function saveContact(a, n) { return true }
        function forgetContact(a) {}
    }

    QtObject {
        id: shell
        signal intentRequested(string requestId, string intent, var params, string requesterName)
        signal viewModuleReadyChanged(string moduleName, bool isReady)
        function module(n) { return fake }
        function isViewModuleReady(n) { return true }
        function request(intent, params, cb) {}
        function respond(id, ok, data, error) {}
        function watch(reply, done, lost) { if (done) done(reply) }
    }
    property var logos: shell

    Loader {
        id: view
        anchors.fill: parent
        onStatusChanged: {
            if (status === Loader.Error) {
                console.log("  FAIL  the view did not load")
                Qt.exit(1)
            }
            if (status === Loader.Ready) {
                item.ready = true
                tick.start()
            }
        }
    }

    // Every screen of the inventory at a phone's width: [what, set it up, put it back].
    readonly property var screens: [
        ["the tokens", function () { v().selectTab(0) }],
        ["a chain's balances that failed, said in words", function () {
            var b = JSON.parse(fake.balancesJson)
            b.push({ chainId: 1, network: "Ethereum", blocked: true, error: "the endpoint timed out after 15000 ms" })
            fake.balancesJson = JSON.stringify(b)
        }, function () {
            fake.balancesJson = JSON.stringify(JSON.parse(fake.balancesJson).filter(function (r) { return r.blocked !== true }))
        }],
        ["a token's screen", function () { v().openTokenDetail("11155111:" + probe.usdc.toLowerCase()) },
                             function () { v().back() }],
        ["Send, filled in, with Advanced open", function () {
            v().selectTab(1)
            obj("toField").text = probe.friend
            obj("amountField").text = "0.25"
            obj("advancedToggle").checked = true
        }, function () { obj("advancedToggle").checked = false }],
        // Priced: the kit's fee rows under the form are full, and must not widen the form.
        ["Send, priced", function () {
            v().selectTab(1)
            obj("toField").text = probe.friend
            obj("amountField").text = "0.25"
            fake.quoteRequestJson = obj("sendForm").formRequest
            fake.quoteJson = JSON.stringify({ ok: true, chainId: 11155111, from: probe.me, to: probe.friend,
                amount: "250000000000000000", amountExact: "0.25", amountSymbol: "ETH", token: null,
                nativeSymbol: "ETH", nonce: 42, gasLimit: 21000, maxFeePerGas: "3171648910",
                maxPriorityFeePerGas: "169400000", feeCeilingWeiDisplay: "0.00006", maxCostWeiDisplay: "0.25006",
                feeSource: "feeHistory", replaces: null, route: "direct", feeRoute: "unknown" })
        }, function () {
            check("...the fee rows were shown", obj("gasLimitRow") !== null && obj("gasLimitRow").visible, true)
            fake.quoteJson = "{}"; fake.quoteRequestJson = ""
        }],
        ["Receive", function () { v().selectTab(2) }],
        ["Activity", function () { v().selectTab(3) }],
        ["another app's call, in detail", function () { v().openTxDetail(probe.h2) }, function () { v().back() }],
        ["a token transfer, in detail", function () { v().openTxDetail(probe.h3) }, function () { v().back() }],
        ["the address book", function () { v().selectTab(4) }],
        ["a stuck nonce, a frozen chain and an error", function () {
            v().selectTab(0)
            fake.blockedNoncesJson = JSON.stringify([{ chainId: 11155111, nonce: 31, behind: 2, why: "stalled",
                since: 1789824900, hash: probe.h1, label: "Send ETH", origin: "uniswap_ui", resend: { tier: "normal" } }])
            fake.blockedChainsJson = JSON.stringify([{ chainId: 1, network: "Ethereum", count: 1, hashes: [probe.h1],
                message: "The verified proxy for Ethereum is not usable: it is still syncing.", action: "wait" }])
            fake.lastError = "eth_rpc: the endpoint for chain 11155111 answered 429 Too Many Requests"
        }, function () { fake.blockedNoncesJson = "[]"; fake.blockedChainsJson = "[]"; fake.lastError = "" }],
        ["verification blocking the chain", function () {
            fake.verifiedProxyJson = JSON.stringify({ ok: true, chainId: 11155111, mode: "required", state: "syncing",
                usable: false, blocking: true, action: "open",
                message: "Verified routing is required for Sepolia but the proxy is still syncing." })
        }, function () { fake.verifiedProxyJson = JSON.stringify({ ok: true, chainId: 11155111, mode: "off" }) }],
        ["every wallet locked", function () { fake.accountsJson = "[]" }],
        ["no wallet at all", function () { fake.signerWalletsJson = "[]" }, function () {
            fake.signerWalletsJson = JSON.stringify([{ seed: "s1", name: "Everyday", locked: false, kinds: ["keystore"] }])
            fake.accountsJson = JSON.stringify([probe.me, probe.other])
        }]
    ]

    // The dialogs: [objectName, open it, close it]. A dialog bound to the state it shows is
    // opened by that state.
    readonly property var dialogs: [
        ["bookAddDialog", function (d) { v().selectTab(4); d.open() }, function (d) { d.close() }],
        ["networkModal", function (d) { d.open() }, function (d) { d.close() }],
        ["pendingDialog", function (d) { fake.pendingRequestId = "snd_1" }, function (d) { fake.pendingRequestId = "" }],
        ["sendOutcomeDialog", function (d) {
            fake.lastSendOutcomeJson = JSON.stringify({ status: "broadcast", hash: probe.h2, hashes: [probe.h2] })
        }, function (d) { v().dismissOutcome(); fake.lastSendOutcomeJson = "" }],
        ["sendReviewDialog", function (d) { v().selectTab(1); d.open() }, function (d) { d.close() }],
        ["intentSendDialog", function (d) {
            fake.intentSendJson = JSON.stringify({ requestId: "req_1", requester: "uniswap_ui", chainId: 11155111,
                from: probe.me, purpose: "Swap 10 USDC for WETH", tier: "normal",
                calls: [{ to: probe.router, value: "0", data: "0x5ae401dc", label: "Swap" }] })
        }, function (d) { fake.intentSendJson = "" }],
        ["resendReviewDialog", function (d) {
            fake.resendReviewJson = JSON.stringify({ request: { chainId: 11155111 }, quote: { ok: true, chainId: 11155111 } })
        }, function (d) { fake.resendReviewJson = "" }]
    ]
    // The dialogs as wide as their content on a desktop, as they were before they were sheets.
    readonly property var contentWide: ["pendingDialog", "sendOutcomeDialog"]
    // The kit's dialogs: their rows are not measured here (see the top of this file).
    readonly property var kitDialogs: ["sendReviewDialog", "intentSendDialog", "resendReviewDialog"]

    // The menus and selects: [objectName, the tab it is on].
    readonly property var menus: [
        ["tokenSortMenu", 0], ["toAccountsMenu", 1], ["sendNetworkPicker", 1], ["sendTokenPicker", 1],
        ["accountPicker", 0]
    ]
    function openMenu(m) { if (m.popup !== undefined && m.popup.open !== undefined) m.popup.open(); else m.open() }
    function closeMenu(m) { if (m.popup !== undefined && m.popup.close !== undefined) m.popup.close(); else m.close() }

    // Phases, each a tick apart so the layouts settle: a screen is set up on one tick and
    // measured on the next.
    property var queue: []
    function plan() {
        var q = []
        q.push(function () { console.log(""); console.log("at " + probe.phone + " px, every screen is one column inside the view") })
        probe.screens.forEach(function (s) {
            q.push(function () { s[1]() })
            q.push(function () {
                fits(s[0] + ": nothing passes the edge", view.item)
                if (s.length > 2) s[2]()
            })
        })
        q.push(function () { v().selectTab(0); console.log(""); console.log("every dialog is a sheet that fits the phone") })
        probe.dialogs.forEach(function (e) {
            q.push(function () { e[1](obj(e[0])) })
            q.push(function () {
                var d = obj(e[0])
                check(e[0] + " is a sheet", d.sheet, true)
                check("...across the window", d.width, probe.width)
                if (probe.kitDialogs.indexOf(e[0]) < 0)
                    fits("...and nothing in it passes its edge", popupItem(d))
                e[2](d)
            })
        })
        q.push(function () { console.log(""); console.log("in a phone-wide window every dropdown, menu and select is a sheet") })
        probe.menus.forEach(function (e) {
            q.push(function () { v().selectTab(e[1]); openMenu(obj(e[0])) })
            q.push(function () {
                var m = obj(e[0])
                check(e[0] + " is a sheet", m.sheet, true)
                fits("...and nothing in it passes its edge", popupItem(m.popup !== undefined && m.popup.contentItem ? m.popup : m))
                closeMenu(m)
            })
        })
        q.push(function () {
            console.log(""); console.log("widened to " + probe.desktop + " px, they are not sheets")
            probe.width = probe.desktop
        })
        probe.dialogs.forEach(function (e) {
            q.push(function () { e[1](obj(e[0])) })
            q.push(function () {
                var d = obj(e[0])
                check(e[0] + " is not a sheet", d.sheet, false)
                // As before it could be a sheet: as wide as what it says, the button under it.
                if (probe.contentWide.indexOf(e[0]) >= 0)
                    check("...and as wide as its content", Math.abs(d.width - d.implicitWidth) <= 1, true)
                if (e[0] === "pendingDialog")
                    check("...Cancel send at its start",
                          Math.round(find(d.contentItem, "cancelSendButton").mapToItem(d.contentItem, 0, 0).x), 0)
                e[2](d)
            })
        })
        probe.menus.forEach(function (e) {
            q.push(function () { v().selectTab(e[1]); openMenu(obj(e[0])) })
            q.push(function () {
                var m = obj(e[0])
                check(e[0] + " is not a sheet", m.sheet, false)
                closeMenu(m)
            })
        })
        q.push(function () { v().selectTab(0) })
        q.push(function () { fits("and the tokens, widened, are inside the view", view.item) })
        // A token's row as before it could narrow: its words beside the glyph, the balance at
        // the row's end.
        q.push(function () {
            var row = obj("tokenRow_1:native"), body = row.contentItem
            var right = function (it) { return it.mapToItem(body, 0, 0).x + it.width }
            check("a token's balance ends where its row does",
                  Math.abs(right(obj("balance_1:native")) - body.width) <= 1, true)
            var start = Theme.size.controlSmall + Theme.spacing.small
            check("...its symbol right after the glyph", Math.round(obj("tokenSymbol_1:native").mapToItem(body, 0, 0).x), start)
            check("...and its name under it", Math.round(obj("tokenName_1:native").mapToItem(body, 0, 0).x), start)
        })
        return q
    }
    Timer {
        id: tick
        interval: 250
        repeat: true
        onTriggered: {
            if (probe.queue.length === 0 && probe.failures >= 0 && !probe.planned) {
                probe.planned = true
                probe.queue = probe.plan()
            }
            if (probe.queue.length === 0) {
                stop()
                console.log("")
                console.log(probe.failures ? "RESULT: " + probe.failures + " FAILED" : "RESULT: ALL PASS")
                Qt.exit(probe.failures ? 1 : 0)
                return
            }
            var step = probe.queue.shift()
            try { step() } catch (e) { probe.failures++; console.log("  FAIL  " + e) }
        }
    }
    property bool planned: false
}
