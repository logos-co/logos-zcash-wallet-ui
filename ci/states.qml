import QtQuick
import QtQuick.Controls

// Drives the view through the first-run choice, where the chain comes from and Use Tor for, against
// a fake backend. Prints STATES-OK, or STATES-FAIL with the cases that disagree.
Item {
    id: scene
    width: 1280; height: 900

    // The host injects `logos`; the view finds this one by name up its context chain.
    property QtObject logos: QtObject {
        signal viewModuleReadyChanged(string moduleName, bool isReady)
        function module(name) { return fake }
        function isViewModuleReady(name) { return true }
        function watch(reply, ok, err) { ok(reply) }
    }

    QtObject {
        id: fake
        property string lastError: ""
        property bool busy: false
        property string pendingJobId: ""
        property string pendingJobKind: ""
        property string lastJobJson: ""
        property string statusJson: "{}"
        property string syncJson: ""
        property string networksJson: JSON.stringify({ networks: ["mainnet", "testnet", "regtest"], active: "mainnet" })
        property string walletsJson: "[]"
        property bool walletsKnown: true
        property string balancesJson: ""
        property string receiveJson: ""
        property string shieldedQrJson: ""
        property string transparentQrJson: ""
        property string serversJson: ""
        property string serverHealthJson: ""
        property string localNodeJson: ""
        property string historyJson: ""
        property int historyPage: 0
        property string sendRequestId: ""
        property string sendStatusJson: "{}"
        property string sendError: ""
        property string migrationJson: ""
        property string migrationPlanJson: ""
        property string migrationJobKind: ""
        property string migrationError: ""
        property string torUseJson: ""
        // An unlock delivered through intents_module, which the backend holds and answers.
        property string unlockWallet: ""
        property string unlockRequest: ""
        signal unlockRequested(string wallet, string request)
        signal accountsManageRequested()
        // Asks through intents_module; how each ended comes back in intentAsked.
        signal intentAsked(string intent, string outcome)
        function askTorManage() { note("askTorManage", []) }
        function askNodeConfigure(network) { note("askNodeConfigure", [network]) }
        function askZakuraConfigure(network) { note("askZakuraConfigure", [network]) }
        // Answers the request named, as the backend does; one it no longer holds stays as it is.
        function dismissUnlock(request) {
            note("dismissUnlock", [request])
            if (request === unlockRequest) { unlockWallet = ""; unlockRequest = "" }
        }
        // What setTorUse answers: "" or the refusal.
        property string torUseRefusal: ""
        property var calls: []
        function note(name, args) { calls = calls.concat([[name].concat(args)]) }
        function last(name) {
            for (var i = calls.length - 1; i >= 0; i--) if (calls[i][0] === name) return calls[i]
            return null
        }
        function count(name) { return calls.filter(function (c) { return c[0] === name }).length }
        function refresh() {}
        function clearAndRefresh() {}
        function setActiveNetwork(n) { note("setActiveNetwork", [n]) }
        function openWallet(name, password) { note("openWallet", [name]) }
        function createWallet(name, password) { note("createWallet", [name]) }
        function restoreWallet(name, password, phrase, birthday) { note("restoreWallet", [name]) }
        function changePassword(oldPassword, newPassword) {}
        function revealSeed(password) { return "" }
        function exportViewingKey(password) { return "" }
        function closeWallet() { note("closeWallet", []) }
        function prepareSend(recipient, amount, memo, mixed) {}
        function shieldAddress(address) {}
        function approveSend(password) {}
        function cancelSend() {}
        function dismissSend() {}
        function planMigration() {}
        function migrateNow() {}
        function approveMigration(password) {}
        function pauseMigration() {}
        function resumeMigration() {}
        function cancelMigration() {}
        // True: the plan is put away. False: kept, as its approval signs.
        property bool keepPlan: false
        function dismissMigrationPlan() { note("dismissMigrationPlan", []); return !keepPlan }
        function newAddress() {}
        function addressValid(t) { return JSON.stringify({ ok: true, valid: false, reason: "not an address" }) }
        function refreshHistory() {}
        function showHistoryPage(p) {}
        function setTorUse(mode) { note("setTorUse", [mode]); return torUseRefusal }
        function setProxy(p) { note("setProxy", [p]); return "" }
        function addServer(address, name) { note("addServer", [address, name]); return "" }
        function removeServer(id) { return "" }
        function setServerEnabled(id, enabled) { return "" }
        function setServerTor(id, tor) { note("setServerTor", [id, tor]); return "" }
        // The node module's answers, kept in serversJson as it reports them.
        function patchServers(change) {
            var s = JSON.parse(serversJson || "{}")
            for (var k in change) s[k] = change[k]
            serversJson = JSON.stringify(s)
        }
        function setLocalNode(enabled) {
            note("setLocalNode", [enabled]); patchServers({ localNode: enabled, chainSource: enabled ? "local" : "public" }); return ""
        }
        function setLocalNodeModule(mod) {
            note("setLocalNodeModule", [mod]); patchServers({ localNodeModule: mod }); return ""
        }
        function setPrunedFallback(on) {
            note("setPrunedFallback", [on]); patchServers({ prunedFallback: on }); return ""
        }
        function setChainSource(source) {
            note("setChainSource", [source]); patchServers({ chainSource: source, localNode: source === "local" }); return ""
        }
        function setOwnServer(address, tor) {
            note("setOwnServer", [address, tor])
            patchServers({ chainSource: "own", localNode: false, own: { id: "own", url: "https://" + address, direct: !tor } })
            return ""
        }
        function setLocalSends(via) { note("setLocalSends", [via]); patchServers({ localSends: via }); return "" }
        function applyPreset(name) { note("applyPreset", [name]); patchServers({ preset: name }); return "" }
        function watchServers(on) {}
        function refreshLocalNode() {}
    }

    function torUse(mode, chosen, migrated) {
        return JSON.stringify({ torUse: mode, torUseChosen: chosen, torUseMigrated: migrated })
    }
    // One operator's server in use, and an onion service on standby, on a list the user keeps.
    readonly property string servers: JSON.stringify({ proxy: "tor", localNode: false, chainSource: "public", localSends: "servers",
                                                       preset: "custom", servers: [
        { id: "zec.rocks", url: "https://zec.rocks:443", operator: "zec.rocks", label: "zec.rocks", enabled: true, source: "preset" },
        { id: "onion", url: "http://" + "a".repeat(56) + ".onion:9067", operator: "Onion", label: "Onion", enabled: false, source: "preset" }
    ] })

    property var bad: []
    // The review sheet's footer height in each phase it is driven through.
    property var footers: []
    function expect(name, got, want) {
        if (JSON.stringify(got) !== JSON.stringify(want)) bad.push(name + ": got " + JSON.stringify(got) + ", want " + JSON.stringify(want))
    }
    // Every object named `name`, through items, popups and loaders.
    function findAll(obj, name, depth, out) {
        if (!obj || (depth || 0) > 80) return out
        if (obj.objectName === name) out.push(obj)
        var kids = []
        if (obj.data) for (var i = 0; i < obj.data.length; i++) kids.push(obj.data[i])
        var lists = [obj.leftActions, obj.rightActions]
        for (var l = 0; l < lists.length; l++)
            if (lists[l]) for (var a = 0; a < lists[l].length; a++) kids.push(lists[l][a])
        if (obj.contentItem && kids.indexOf(obj.contentItem) < 0) kids.push(obj.contentItem)
        if (obj.item && kids.indexOf(obj.item) < 0) kids.push(obj.item)
        for (var k = 0; k < kids.length; k++) findAll(kids[k], name, (depth || 0) + 1, out)
        return out
    }
    function find(name) { var all = findAll(view.item, name, 0, []); return all.length ? all[0] : null }
    function prop(name, p) { var o = find(name); return o ? o[p] : "<no " + name + ">" }
    function shown(name) { return prop(name, "visible") }
    // The servers pane is in Settings and in a sheet: true when any copy of `name` is visible.
    function shownAny(name) { return findAll(view.item, name, 0, []).some(function (o) { return o.visible === true }) }
    function click(name) { var o = find(name); if (o) o.clicked(); else bad.push("no " + name + " to click") }
    function checks(prefix) {
        return ["identifying", "all", "none"].map(function (k) { return prop(prefix + "_" + k, "checked") })
    }
    function tags(prefix, tag) {
        return ["identifying", "all", "none"].map(function (k) { return shown(prefix + tag + "_" + k) })
    }
    // The visible copy of `name`, or null.
    function vis(name) { return findAll(view.item, name, 0, []).filter(function (o) { return o.visible })[0] || null }
    function visCount(name) { return findAll(view.item, name, 0, []).filter(function (o) { return o.visible }).length }
    function setText(name, text) { var o = vis(name); if (o) o.text = text; else bad.push("no " + name + " to type into") }
    function yOf(name) { var o = vis(name); return o ? Math.round(o.mapToItem(null, 0, 0).y) : -1 }

    // The outermost visible items under `item` whose right edge passes `limit`'s, or the right edge of
    // the bordered box they sit in. A sideways scroller's content is its own.
    function pastEdge(item, limit) {
        var out = []
        function name(it) { return (it.objectName ? it.objectName + " " : "") + String(it).replace(/\(0x.*$/, "").replace(/_QMLTYPE_\d+/, "") }
        function walk(it, right, box) {
            if (!it || !it.visible || it.width <= 0 || it.opacity === 0) return
            // An empty plain Item draws nothing; a list keeps one of those.
            if (String(it).indexOf("QQuickItem(") === 0 && it.children.length === 0) return
            var r = it.mapToItem(limit, 0, 0).x + it.width
            if (r > right + 1) {
                var chain = [], p = it.parent
                for (var k = 0; p && k < 3; k++, p = p.parent) chain.push(name(p))
                out.push(name(it) + " to " + Math.round(r) + " past " + box + " at " + Math.round(right) + " in " + chain.join(" < "))
                return
            }
            if (it.contentWidth !== undefined && it.flickableDirection !== undefined && it.contentWidth > it.width + 1) return
            // A tab bar places its own tabs: Basecamp 0.4.0's shares its width out among them, later ones scroll.
            if (String(it).indexOf("LogosTabBar") === 0) return
            var bordered = it.border !== undefined && it.border.width > 0
            for (var i = 0; i < it.children.length; i++) walk(it.children[i], bordered ? r : right, bordered ? name(it) : box)
        }
        walk(item, limit.width, "the view")
        return out
    }
    // A wallet open with something on every tab: balances, a transparent address to shield, Orchard
    // to migrate, a migration under way, history with a migration, and a receive address.
    function seedWallet() {
        var t = "t1Rv4exT7bqhZqi2j7xz8bUHDMxwosrjADU", u = "u1" + "kq9hz0ppqzcmlx4c2vsr5ttq0cw9n3lfg0w8cnmfmtjh7tyx2mnvvnpv5h4s5gz6zclnpjmm4ztd3u8l9q2nr0rj6vufrv3q"
        var txid = "9f2c41b7a85e0d6c3f1b2a4e6d8c0b9a7f5e3d1c2b4a6f8e0d2c4b6a8f0e2d4c"
        fake.serversJson = scene.servers
        fake.torUseJson = scene.torUse("all", true, false)
        fake.statusJson = JSON.stringify({ open: true, name: "travel-wallet-for-the-long-summer-trip", network: "mainnet", birthdayHeight: 2726400 })
        fake.syncJson = JSON.stringify({ state: "syncing", tip: 3100000, birthday: 2726400, fullyScanned: 3050000, blocksLeft: 50000, etaSecs: 1800 })
        fake.balancesJson = JSON.stringify({ ready: true, chainTip: 3100000, shieldingThreshold: 100000,
            spendPool: { spendable: 1234560000, total: 1244560000, pending: 10000000, spendableZec: "12.3456", totalZec: "12.4456", pendingZec: "0.1" },
            pools: { transparent: { spendable: 250001000, total: 250001000, uneconomic: 1000, totalZec: "2.50001", spendableZec: "2.50001", pendingZec: "0", uneconomicZec: "0.00001" } },
            transparentAddresses: [ { address: t, spendable: 250000000, total: 250000000, totalZec: "2.5", uneconomic: 0 },
                                    { address: t.replace("Rv4", "Kz5"), spendable: 1000, total: 1000, totalZec: "0.00001", uneconomic: 1000, uneconomicZec: "0.00001" } ],
            orchardToMigrate: { spendable: 500000000, total: 500000000, spendableZec: "5", totalZec: "5" } })
        fake.migrationJson = JSON.stringify({ status: "complete", id: "run0", migratable: 500000000, migrated: 500000000, migratedZec: "5", transactions: 12 })
        fake.receiveJson = JSON.stringify({ unified: u, transparent: t })
        var bits = ""; for (var i = 0; i < 53 * 53; i++) bits += (i % 3 === 0) ? "1" : "0"
        fake.shieldedQrJson = JSON.stringify({ size: 53, bits: bits })
        fake.transparentQrJson = fake.shieldedQrJson
        fake.historyJson = JSON.stringify({ page: 0, pageSize: 25, rows: [
            { kind: "sent", txid: txid, height: 3049990, time: 1764720000, deltaZec: "-1.5001", fee: 10000, feeZec: "0.0001",
              sentToOthers: 150000000, sentToOthersZec: "1.5", sentToSelf: 20000000, sentToSelfZec: "0.2", pools: ["sapling", "orchard"],
              amountMadePublic: 150000000, amountMadePublicZec: "1.5",
              to: [{ address: u, pool: "orchard", amountZec: "1.5" }], memos: ["Thanks for the coffee and the long chat about Zcash"] },
            { kind: "migration", txid: "a1" + txid.slice(2), height: 3049900, time: 1764710000, deltaZec: "0", amountMadePublic: 100000000, pending: true, expiryHeight: 3050100 },
            { kind: "shielded", txid: "d4" + txid.slice(2), height: 3048000, time: 1764500000, deltaZec: "-0.0001", shielded: 250000000,
              shieldedZec: "2.5", fee: 10000, feeZec: "0.0001", pools: ["transparent", "orchard"] } ] })
    }
    // What a narrowed view checks on each screen and in each dialog.
    function narrowCheck(what) {
        var past = scene.pastEdge(view.item, view.item)
        if (past.length) bad.push(what + " at " + view.item.width + " px: " + past.join(", "))
    }
    function dialogCheck(name, wantSheet) {
        var d = find(name)
        if (!d) { bad.push("no " + name); return }
        expect(name + (wantSheet ? " is a sheet at " : " is not a sheet at ") + view.item.width + " px", [d.visible, d.sheet], [true, wantSheet])
        var past = scene.pastEdge(d.contentItem.parent, view.item)
        if (past.length) bad.push(name + " at " + view.item.width + " px: " + past.join(", "))
        d.close()
    }
    readonly property var dialogNames: ["openWalletSheet", "createWalletSheet", "restoreWalletSheet", "networkSheet", "changePasswordSheet",
                                        "revealSeedSheet", "exportViewingKeySheet", "cancelMigrationSheet", "mixedPoolsSheet", "approveSheet"]

    property var steps: [
        function (v) {
            expect("a backend without tor_use: no notice", shown("nodeSetupNotice"), false)
            expect("...the Wallets screen", shown("walletsPage"), true)
            // An existing install: today's all-Tor routing, migrated, not chosen yet.
            fake.torUseJson = scene.torUse("all", false, true)
        },
        function (v) {
            expect("not chosen yet: the Wallets screen, with a notice", shown("walletsPage") + " " + shown("nodeSetupNotice"), "true true")
            expect("...naming the network", prop("nodeSetupNotice", "title"), "Set up Node for mainnet")
            expect("...no first-run screen", findAll(view.item, "torUsePage", 0, []).length, 0)
            expect("create and restore wait for it", [prop("createWalletButton", "enabled"), prop("restoreWalletButton", "enabled")], [false, false])
            expect("the network, picked in the header", prop("networkPicker", "displayText") + " " + prop("networkPicker", "enabled"), "mainnet true")
            expect("...not on the Wallets screen", shown("networkBox"), "<no networkBox>")
            click("nodeSetupButton")
        },
        function (v) {
            expect("Open Node opens the sheet", shown("networkSheet"), true)
            expect("...saying it isn't saved", vis("nodeSetupSheetNotice") ? vis("nodeSetupSheetNotice").title : "", "Not saved for mainnet yet")
            expect("...for this network", vis("chainNetworkLine") ? vis("chainNetworkLine").text : "", "For mainnet. Each network has its own setting.")
            expect("...in the shared words", vis("torUseIntro") ? vis("torUseIntro").text : "", v.torUseIntro)
            expect("existing install: its routing checked", ["identifying", "all", "none"].map(function (k) { return vis("torUseSetting_" + k).checked }),
                   [false, true, false])
            expect("...identifying still Recommended", vis("torUseSettingRecommended_identifying") !== null, true)
            expect("...no Current tag any more", findAll(view.item, "torUseSettingCurrent_all", 0, []).length, 0)
            expect("...each option with an i, nothing spelled out under it", ["identifying", "all", "none"].map(function (m) {
                return vis("torUseSettingInfo_" + m) !== null && ["Happens_", "Pros_", "Cons_"].every(function (k) {
                    return findAll(view.item, "torUseSetting" + k + m, 0, []).length > 0 && vis("torUseSetting" + k + m) === null }) }), [true, true, true])
            var idInfo = vis("torUseSettingInfo_identifying")
            idInfo.clicked()
            expect("...its i opens what happens, pros and cons", [idInfo.opened, idInfo.title, ["Happens_", "Pros_", "Cons_"].map(function (k) {
                return vis("torUseSetting" + k + "identifying") !== null })], [true, "Only what identifies you", [true, true, true]])
            idInfo.close()
            expect("...and what every mode shares", shownAny("torUseEveryMode"), true)
            expect("the button saves", prop("networkSheetDone", "text"), "Save")
            click("networkSheetDone")
            expect("Save keeps the existing routing", fake.last("setTorUse"), ["setTorUse", "all"])
        },
        function (v) {
            expect("saved: the sheet closes, the notice goes", shown("networkSheet") + " " + shown("nodeSetupNotice"), "false false")
            expect("create is offered", prop("createWalletButton", "enabled"), true)
            // A fresh install, in a new session.
            v.torUseAnswered = false
            fake.torUseJson = scene.torUse("identifying", false, false)
        },
        function (v) {
            expect("fresh install: the notice again", shown("nodeSetupNotice"), true)
            click("networkSettingsButton")
        },
        function (v) {
            expect("fresh: identifying checked", ["identifying", "all", "none"].map(function (k) { return vis("torUseSetting_" + k).checked }),
                   [true, false, false])
            fake.torUseRefusal = "close the wallet to change this"
            click("networkSheetDone")
            expect("Save sends identifying", fake.last("setTorUse"), ["setTorUse", "identifying"])
        },
        function (v) {
            expect("a refusal shows in the sheet", vis("nodeSetupNote") ? vis("nodeSetupNote").message : "", "close the wallet to change this")
            expect("...which stays open", shown("networkSheet"), true)
            fake.torUseRefusal = ""
            vis("torUseSetting_none").clicked()
            expect("picking an option saves it", fake.last("setTorUse"), ["setTorUse", "none"])
        },
        function (v) {
            expect("...so the button is Done", [prop("networkSheetDone", "text"), v.nodeSetupNeeded], ["Done", false])
            v.closeSheets()
            v.torUseAnswered = false
        },
        function (v) {
            click("nodeSetupButton")
        },
        function (v) {
            vis("sourceOwn").clicked()
        },
        function (v) {
            expect("your own node: picked, Use Tor for gone", [vis("sourceOwn").checked, vis("torUsePane")], [true, null])
            expect("...on your own node", shownAny("ownNodeBranch"), true)
            expect("...saved as In Logos at once, node running or not", [fake.last("setLocalNode"), v.chainSource], [["setLocalNode", true], "local"])
            expect("...saying the wallet waits for the node", shownAny("ownNodePickLine"), true)
            click("networkSheetDone")
            expect("...Save still stores the mode", fake.last("setTorUse"), ["setTorUse", "identifying"])
        },
        function (v) {
            expect("saved: the sheet closes", shown("networkSheet"), false)
            fake.torUseJson = scene.torUse("all", true, false)
            v.torUseAnswered = false
            fake.networksJson = JSON.stringify({ networks: ["mainnet", "testnet", "regtest"], active: "testnet" })
            fake.torUseJson = JSON.stringify({ torUse: "identifying", torUseChosen: false, torUseMigrated: false, network: "testnet" })
        },
        function (v) {
            expect("another network asks for itself", shown("nodeSetupNotice") + " " + prop("nodeSetupNotice", "title"), "true Set up Node for testnet")
            expect("...the header shows it", prop("networkPicker", "displayText"), "testnet")
            fake.networksJson = JSON.stringify({ networks: ["mainnet", "testnet", "regtest"], active: "mainnet" })
            fake.torUseJson = scene.torUse("all", true, false)
        },
        function (v) {
            expect("back on mainnet: chosen there", shown("nodeSetupNotice") + " " + prop("networkPicker", "displayText"), "false mainnet")
            // Not chosen, but a wallet is open.
            fake.torUseJson = scene.torUse("identifying", false, false)
            fake.serversJson = scene.servers
            fake.statusJson = JSON.stringify({ open: true, name: "w", network: "mainnet" })
        },
        function (v) {
            expect("never over an open wallet", v.nodeSetupNeeded, false)
            expect("...whose tabs show", shown("walletTabs"), true)
            v.selectTab(4)
        },
        function (v) {
            var opts = ["identifying", "all", "none"].map(function (k) { return findAll(view.item, "torUseSetting_" + k, 0, []) })
            expect("Settings has the three options", opts.map(function (o) { return o.length > 0 }), [true, true, true])
            expect("...disabled while a wallet is open",
                   opts.map(function (o) { return o.some(function (r) { return r.enabled === true }) }), [false, false, false])
            expect("...saying why", shownAny("torUseLockedLine"), true)
            expect("...the current mode checked", opts.map(function (o) { return o.length > 0 && o[0].checked }), [true, false, false])
            fake.statusJson = "{}"
            fake.torUseJson = scene.torUse("identifying", true, false)
        },
        function (v) {
            click("networkSettingsButton")
        },
        function (v) {
            expect("the sheet opens", shown("networkSheet"), true)
            expect("with no wallet open, Settings is enabled", prop("torUseSetting_identifying", "enabled"), true)
            expect("...with no lock line", shownAny("torUseLockedLine"), false)
            expect("the sheet closed: a pick that saved nothing is dropped", v.ownNodeOpen, false)
            expect("public sources: picked", [prop("sourcePublic", "checked"), prop("sourceOwn", "checked")], [true, false])
            expect("...your own node marked most private", shownAny("sourceOwnBadge"), true)
            expect("...its branch closed", shownAny("ownNodeBranch"), false)
            var ys = ["sourceOwn", "sourcePublic", "torUseSetting_all", "torUseSetting_identifying", "torUseSetting_none",
                      "publicTorBuiltIn", "addServerPane"].map(scene.yOf)
            expect("one tree: own node, public sources, Use Tor for, Which Tor, then servers",
                   ys.every(function (y, i) { return y >= 0 && (i === 0 || y > ys[i - 1]) }) ? "in order" : JSON.stringify(ys), "in order")
            expect("...for this network", prop("chainNetworkLine", "text"), "For mainnet. Each network has its own setting.")
            expect("...and what every mode shares", shownAny("torUseEveryMode"), true)
            expect("...options with what happens, pros and cons behind an i", shownAny("torUseSettingInfo_identifying") && !shownAny("torUseSettingCons_identifying"), true)
            expect("...the servers' choices too", ["serversPickedInfo", "serversChosenInfo"].map(shownAny).concat([shownAny("serversPickedNote")]), [true, true, false])
            expect("identifying: no per-server Tor switch", shownAny("torSwitch_zec.rocks"), false)
            expect("...Which Tor: the one with Logos, with its chip and Manage Tor",
                   [prop("publicTorBuiltIn", "checked"), shownAny("publicManageTor"), shownAny("proxyField")], [true, true, false])
            vis("publicManageTor").activate()
            expect("Manage Tor has the backend ask tor.manage", fake.last("askTorManage"), ["askTorManage"])
            fake.intentAsked("tor.manage", "unavailable")
            expect("...and says when the app is missing", v.torNote, "The Tor app is not installed.")
            fake.intentAsked("tor.manage", "timeout")
            expect("...or that the request did not go through", v.torNote, "That request did not go through (timeout).")
            fake.intentAsked("tor.manage", "cancelled")
            expect("...and nothing once the person cancels", v.torNote, "")
            expect("...and one operator sees both sides",
                   String(prop("oneOperatorNotice", "message")).indexOf("sees both sides") >= 0, true)
            click("publicTorOwn")
        },
        function (v) {
            expect("your own Tor: its field", vis("proxyField") !== null, true)
            expect("...no Manage Tor", shownAny("publicManageTor"), false)
            setText("proxyField", "socks5h://127.0.0.1:9050")
            click("saveProxyButton")
            expect("...Use it sets the proxy", fake.last("setProxy"), ["setProxy", "socks5h://127.0.0.1:9050"])
            click("publicTorBuiltIn")
        },
        function (v) {
            expect("back to the Tor with Logos", [prop("publicTorBuiltIn", "checked"), shownAny("proxyField")], [true, false])
            click("serversPicked")
            expect("servers picked for you: the two operators' preset", fake.last("applyPreset"), ["applyPreset", "two-operators"])
            expect("...in every mode one operator checks the blocks from the other",
                   [String(prop("serversPickedNote", "text")).indexOf("each checking the blocks") >= 0,
                    String(prop("operatorsInfo", "text")).indexOf("checks the first one's chain") >= 0,
                    String(prop("operatorsInfo", "text")).indexOf("only a server of the operator you sync from") >= 0], [true, true, true])
        },
        function (v) {
            expect("...shown read-only", [shownAny("addServerPane"), visCount("removeServer_zec.rocks"), shownAny("pickedHealth_zec.rocks")],
                   [false, 0, true])
            click("serversChosen")
            expect("servers you choose: the list as it is", fake.last("applyPreset"), ["applyPreset", "custom"])
            click("sourceOwn")
        },
        function (v) {
            expect("your own node: picked before anything is saved", [prop("sourceOwn", "checked"), prop("sourcePublic", "checked")], [true, false])
            expect("...In Logos saved at once, though no node runs", [fake.count("setLocalNode"), fake.last("setLocalNode"), v.chainSource],
                   [2, ["setLocalNode", true], "local"])
            expect("...one note of benefits and costs, behind its i", [findAll(view.item, "ownNodeNote", 0, []).length, visCount("ownNodeNote"),
                   shownAny("sourceOwnInfo")], [1, 0, true])
            expect("...no Use Tor for, no public Tor, no servers",
                   [shownAny("torUseSetting_identifying"), shownAny("publicTorBuiltIn"), shownAny("addServerPane"), shownAny("serverRows")],
                   [false, false, false, false])
            expect("...In Logos choosable while no node runs", prop("ownNodeInLogos", "enabled"), true)
            expect("...and picked, the default place", [prop("ownNodeInLogos", "checked"), prop("ownNodeAtAddress", "checked")], [true, false])
            expect("...the wallet waits for the node: Auto, none found", vis("ownNodePickLine") ? vis("ownNodePickLine").text : "",
                   "The wallet reads only from your node in Logos, so it waits while Zebra or Zakura isn't running for mainnet.")
            expect("...with its sending choice already", shownAny("localSendsPane"), true)
            vis("manageLocalNodeButton").clicked()
            expect("Open Zcash Zebra Node has the backend ask zcash.node.configure for this network",
                   fake.last("askNodeConfigure"), ["askNodeConfigure", "mainnet"])
            fake.intentAsked("zcash.node.configure", "unavailable")
            expect("...and says when the app is missing", vis("localNodeNote") ? vis("localNodeNote").text : "", "The Zcash Zebra Node app is not installed.")
            v.localNodeNote = ""
            fake.localNodeJson = JSON.stringify({ available: true, network: "mainnet",
                                                  status: { state: "running", network: "mainnet", height: 100, estimatedHeight: 100, peers: 8 } })
        },
        function (v) {
            expect("In Logos on once Zebra runs this network", prop("ownNodeInLogos", "enabled"), true)
            expect("...already In Logos, nothing more sent", [fake.count("setLocalNode"), v.chainSource], [2, "local"])
            expect("...and the waiting line gone", shownAny("ownNodePickLine"), false)
            click("ownNodeInLogos")
            expect("...picking it again sends nothing more", [fake.count("setLocalNode"), fake.last("setLocalNode")], [2, ["setLocalNode", true]])
        },
        function (v) {
            expect("In Logos: picked", [prop("ownNodeInLogos", "checked"), prop("ownNodeAtAddress", "checked")], [true, false])
            expect("...the node's state and peer line", [shownAny("localNodeState"), shownAny("localNodePeersLine")], [true, true])
            expect("...sending through public servers, over Tor, recommended",
                   [prop("localSends_servers", "checked"), shownAny("localSends_serversBadge")], [true, true])
            expect("...and the node is never told who sent it",
                   [String(prop("localSends_serversNote", "text")).indexOf("isn't told who sent it") >= 0, String(prop("localSends_serversNote", "text")).indexOf("through your node")],
                   [true, -1])
            expect("...with Which Tor under it", shownAny("localSendsTorBuiltIn"), true)
            expect("...and still no Use Tor for", shownAny("torUseSetting_identifying"), false)
            expect("...a server is contacted", v.serversInUse, true)
            click("localSends_node")
            expect("through your node", fake.last("setLocalSends"), ["setLocalSends", "node"])
        },
        function (v) {
            expect("through your node: picked", [prop("localSends_node", "checked"), prop("localSends_servers", "checked")], [true, false])
            expect("...no Which Tor", shownAny("localSendsTorBuiltIn"), false)
            expect("...no server contacted, so no server badge on Home", v.serversInUse, false)
            click("ownNodeAtAddress")
        },
        function (v) {
            expect("at an address: the field, nothing saved yet", [shownAny("ownServerField"), fake.count("setOwnServer")], [true, 0])
            expect("...In Logos no longer shows as picked", prop("ownNodeInLogos", "checked"), false)
            expect("...nor its sending choice", shownAny("localSendsPane"), false)
            setText("ownServerField", "192.168.1.20")
        },
        function (v) {
            expect("a LAN address is reached directly", vis("ownServerReach") ? vis("ownServerReach").text : "",
                   "Reached directly. Tor can't reach your network.")
            expect("...with no Tor switch and no Which Tor", [shownAny("ownServerTorSwitch"), shownAny("ownServerTorBuiltIn")], [false, false])
            setText("ownServerField", "a".repeat(56) + ".onion:9067")
        },
        function (v) {
            expect("an onion address always goes through Tor", vis("ownServerReach") ? vis("ownServerReach").text : "",
                   "Always reached through Tor.")
            expect("...then Which Tor, no switch", [shownAny("ownServerTorBuiltIn"), shownAny("ownServerTorSwitch")], [true, false])
            setText("ownServerField", "node.example.com:9067")
        },
        function (v) {
            expect("an internet address: Reach it through Tor, on by default",
                   [shownAny("ownServerReach"), shownAny("ownServerTorSwitch"), prop("ownServerTorSwitch", "checked")], [false, true, true])
            expect("...saying what going without it shows", shownAny("ownServerTorLine"), true)
            expect("...with Which Tor", shownAny("ownServerTorBuiltIn"), true)
            click("ownServerTorSwitch")
        },
        function (v) {
            expect("switched off before Save: no Which Tor", [prop("ownServerTorSwitch", "checked"), shownAny("ownServerTorBuiltIn")], [false, false])
            expect("...and nothing sent", fake.count("setOwnServer"), 0)
            click("saveOwnServerButton")
            expect("Save sends the address and its Tor switch", fake.last("setOwnServer"), ["setOwnServer", "node.example.com:9067", false])
        },
        function (v) {
            expect("saved: at an address is the source", [prop("ownNodeAtAddress", "checked"), prop("ownNodeInLogos", "checked")], [true, false])
            expect("...the field shows it as saved", prop("ownServerField", "text"), "https://node.example.com:9067")
            expect("...its switch as saved", prop("ownServerTorSwitch", "checked"), false)
            expect("...and its health", shownAny("ownServerHealth"), true)
            expect("an older node module: no sending choice at an address", shownAny("ownSendsPane"), false)
            expect("...and the note says such a server sends itself",
                   String(prop("ownNodeNote", "text")).indexOf("always hands them to its node") >= 0, true)
            fake.patchServers({ localSendsFor: ["local", "own"] })
        },
        function (v) {
            expect("a node module that has it: Sending payments at an address", shownAny("ownSendsPane"), true)
            expect("...as set for In Logos: through your server", [prop("ownSends_node", "checked"), prop("ownSends_servers", "checked")],
                   [true, false])
            expect("...naming your server", [prop("ownSends_node", "text"), String(prop("ownSends_nodeNote", "text")).indexOf("Your server's node") >= 0],
                   ["Through your server", true])
            expect("...and the note says so", String(prop("ownNodeNote", "text")).indexOf("a server at an address hands them to its node") >= 0, true)
            expect("...no Which Tor for sends", shownAny("ownSendsTorBuiltIn"), false)
            click("ownSends_servers")
            expect("through public servers", fake.last("setLocalSends"), ["setLocalSends", "servers"])
        },
        function (v) {
            expect("through public servers: picked, recommended",
                   [prop("ownSends_servers", "checked"), shownAny("ownSends_serversBadge"), prop("ownSends_node", "checked")], [true, true, false])
            expect("...through the list's operators", vis("ownSendsServersLine") ? vis("ownSendsServersLine").text : "",
                   "Through zec.rocks, the servers under Public sources.")
            expect("...your server's node isn't the one that sends it",
                   String(prop("ownSends_serversNote", "text")).indexOf("not through your server's node") >= 0, true)
            expect("...your server reached directly, so Which Tor sits under sends",
                   [shownAny("ownSendsTorBuiltIn"), shownAny("ownServerTorBuiltIn")], [true, false])
            click("ownServerTorSwitch")
            expect("a saved address's switch applies at once", fake.last("setOwnServer"), ["setOwnServer", "https://node.example.com:9067", true])
            // The fake prefixes https:// again; keep the address as the node module would.
            fake.patchServers({ own: { id: "own", url: "https://node.example.com:9067", direct: false } })
        },
        function (v) {
            expect("your server through Tor: one Which Tor, under the server",
                   [shownAny("ownServerTorBuiltIn"), shownAny("ownSendsTorBuiltIn")], [true, false])
            fake.patchServers({ servers: [] })
        },
        function (v) {
            expect("no public server on: your server sends them itself", vis("ownSendsServersLine") ? vis("ownSendsServersLine").text : "",
                   "No server under Public sources is on, so your server sends them itself.")
            fake.patchServers({ servers: JSON.parse(scene.servers).servers })
            click("sourcePublic")
            expect("public sources again", fake.last("setChainSource"), ["setChainSource", "public"])
        },
        function (v) {
            click("sourceOwn")
            expect("your own node with Zebra running: In Logos at once", [fake.count("setLocalNode"), fake.last("setLocalNode")],
                   [3, ["setLocalNode", true]])
            expect("...even with an address saved before", [v.chainSource, prop("ownNodeInLogos", "checked"), prop("ownNodeAtAddress", "checked")],
                   ["local", true, false])
            click("sourcePublic")
            expect("public sources again", fake.last("setChainSource"), ["setChainSource", "public"])
        },
        function (v) {
            expect("public: its branch is back", [shownAny("publicBranch"), shownAny("ownNodeBranch")], [true, false])
            fake.torUseJson = scene.torUse("all", true, false)
        },
        function (v) {
            expect("everything: the per-server Tor switch", shownAny("torSwitch_zec.rocks"), true)
            expect("...and Which Tor", shownAny("publicTorBuiltIn"), true)
            expect("...one operator, no timing line",
                   String(prop("oneOperatorNotice", "message")).indexOf("sees both sides") >= 0, false)
            fake.torUseJson = scene.torUse("none", true, false)
        },
        function (v) {
            expect("nothing: no per-server Tor switch", shownAny("torSwitch_zec.rocks"), false)
            expect("...no Which Tor", [shownAny("publicTorBuiltIn"), shownAny("publicTorOwn")], [false, false])
            expect("...nor Manage Tor", shownAny("publicManageTor"), false)
            // A backend that predates the setting: as before, every switch through Tor.
            fake.torUseJson = ""
        },
        function (v) {
            expect("no setting from an old backend", shownAny("torUsePane"), false)
            expect("...the per-server Tor switch as before", shownAny("torSwitch_zec.rocks"), true)
            // A backend that predates chainSource: the local node switch is all it has.
            fake.serversJson = JSON.stringify({ proxy: "tor", localNode: true, servers: JSON.parse(scene.servers).servers })
        },
        function (v) {
            expect("old backend: its local node reads as In Logos", [prop("sourceOwn", "checked"), prop("ownNodeInLogos", "checked")], [true, true])
            expect("...with no address or sending choice it can't keep", [shownAny("ownNodeAtAddress"), shownAny("localSendsPane")], [false, false])
            click("sourcePublic")
            expect("...public turns the local node off", fake.last("setLocalNode"), ["setLocalNode", false])
            fake.serversJson = scene.servers
            v.closeSheets()
            // Another app asks to unlock a wallet before the choice is made: the backend holds it.
            fake.torUseJson = scene.torUse("identifying", false, false)
            fake.unlockWallet = "w"; fake.unlockRequest = "dw"
            fake.unlockRequested("w", "dw")
        },
        function (v) {
            expect("an unlock waits for the choice", shown("openWalletSheet"), false)
            expect("...behind the notice", shown("nodeSetupNotice"), true)
            fake.torUseJson = scene.torUse("identifying", true, false)
        },
        function (v) {
            expect("...then its sheet opens", shown("openWalletSheet"), true)
            expect("...for that wallet", prop("openNameField", "text"), "w")
            // A newer ask: the backend answers the one on screen and holds the new one.
            fake.unlockWallet = "v"; fake.unlockRequest = "dv"
            fake.unlockRequested("v", "dv")
        },
        function (v) {
            expect("a newer unlock takes the sheet", [shown("openWalletSheet"), prop("openNameField", "text")], [true, "v"])
            expect("...saying another app asked", shown("unlockAskedLine"), true)
            v.closeSheets()
        },
        function (v) {},
        function (v) {
            expect("closed: the backend is told which request it showed, and answers it", fake.last("dismissUnlock"), ["dismissUnlock", "dv"])
            expect("...the view forgets it", prop("zcashWalletInternals", "unlockPending"), false)
            fake.unlockWallet = "w"; fake.unlockRequest = "dw"
            fake.unlockRequested("w", "dw")
        },
        function (v) {
            expect("asked again: its sheet opens", [shown("openWalletSheet"), prop("openNameField", "text")], [true, "w"])
            setText("openPasswordField", "pw")
            click("openButton")
            expect("Open sends the open for that wallet", fake.last("openWallet"), ["openWallet", "w"])
        },
        function (v) {},
        function (v) {
            expect("...and leaves the answer to the backend", fake.count("dismissUnlock"), 1)
            // The backend answered once the open settled.
            fake.unlockWallet = ""; fake.unlockRequest = ""
        },
        function (v) {
            expect("answered: the view forgets it", [prop("zcashWalletInternals", "unlockPending"), v.unlockOpenSent, v.backendUnlockRequest], [false, false, ""])
            fake.statusJson = JSON.stringify({ open: true, name: "w", network: "mainnet" })
        },
        function (v) {
            v.selectTab(0)
            fake.accountsManageRequested()
            expect("zcash.accounts.manage through intents_module shows Settings", v.page, 4)
            fake.statusJson = "{}"
        },
        // ---- a send the app prepared: its backend asked the wallet backend for it ----
        function (v) {
            fake.statusJson = JSON.stringify({ open: true, name: "w", network: "mainnet" })
            v.lastRequest = { to: "t1Rv4exT7bqhZqi2j7xz8bUHDMxwosrjADU", amount: "1", memo: "" }
            fake.sendRequestId = "own1"
            fake.sendStatusJson = JSON.stringify({ state: "preparing", requester: "zcash_wallet_ui_backend" })
        },
        function (v) {
            expect("a send the app's backend asked for is the app's own: no Requested by",
                   [findAll(view.item, "sendRequestedBy", 0, []).length > 0, shownAny("sendRequestedBy")], [true, false])
            fake.sendStatusJson = JSON.stringify({ state: "failed", requester: "zcash_wallet_ui_backend",
                                                   error: "needs_mixed_pools: no single pool holds enough" })
        },
        function (v) {
            expect("...and needing two pools, it asks whether to pay from both", shown("mixedPoolsSheet"), true)
            v.closeSheets()
            fake.sendRequestId = ""; fake.sendStatusJson = "{}"; fake.statusJson = "{}"
            v.lastRequest = null
        },
        // ---- the review sheet keeps its footer, and so its height and place, in every phase ----
        function (v) {
            fake.statusJson = JSON.stringify({ open: true, name: "w", network: "mainnet" })
            v.lastRequest = { to: "t1Rv4exT7bqhZqi2j7xz8bUHDMxwosrjADU", amount: "1", memo: "" }
            fake.sendRequestId = "steady1"
            fake.sendStatusJson = JSON.stringify({ state: "preparing", requester: "zcash_wallet_ui_backend" })
        },
        function (v) {
            scene.footers = [find("reviewSheet").footerItem.height]
            fake.sendStatusJson = JSON.stringify({ state: "signing", requester: "zcash_wallet_ui_backend" })
        },
        function (v) {
            scene.footers = scene.footers.concat([find("reviewSheet").footerItem.height])
            fake.sendStatusJson = JSON.stringify({ state: "failed", requester: "zcash_wallet_ui_backend",
                                                   error: "needs_mixed_pools: no single pool holds enough" })
        },
        function (v) {
            var h = scene.footers.concat([find("reviewSheet").footerItem.height])
            expect("the review sheet's footer keeps its height preparing, signing and asking about pools",
                   [h[0] > 0, h[1] === h[0], h[2] === h[0]], [true, true, true])
            v.closeSheets()
            fake.sendRequestId = ""; fake.sendStatusJson = "{}"; fake.statusJson = "{}"
            v.lastRequest = null
        },
        function (v) {
            // A short window: the Node sheet scrolls, and its bar must leave the pane's right edge clear.
            v.closeSheets()
            scene.height = 560
            find("networkSheet").open()
        },
        function (v) {
            var sv = find("networkSheet").contentItem, line = vis("chainNetworkLine")
            expect("a short window: the Node sheet scrolls", sv.effectiveScrollBarWidth > 0, true)
            expect("...and its bar leaves the pane's right edge clear",
                   line ? Math.round(line.mapToItem(sv, line.width, 0).x) <= sv.width - sv.effectiveScrollBarWidth : "<no chainNetworkLine>", true)
            v.closeSheets()
            scene.height = 900
        },
        // ---- logos-basecamp#558: a list read refused at startup is unread, not empty ----
        function (v) {
            fake.statusJson = "{}"
            fake.walletsJson = "[]"
            fake.walletsKnown = false
            fake.lastError = "wallets: the wallet backend did not answer"
        },
        function (v) {},
        function (v) {
            expect("an unread wallet list doesn't say there are none", shown("walletsEmpty"), false)
            fake.walletsKnown = true
            fake.lastError = ""
        },
        function (v) {},
        function (v) { expect("...and once read and empty, it does", shown("walletsEmpty"), true) },
        // ---- a phone's width: what the view gets in a 390 px window beside Basecamp's sidebar ----
        function (v) {
            fake.statusJson = "{}"
            fake.walletsJson = JSON.stringify([{ name: "travel-wallet-for-the-long-summer-trip", network: "mainnet", birthdayHeight: 3012345 }])
            fake.torUseJson = scene.torUse("identifying", false, false)
            fake.lastError = "open: the wallet core could not read the wallet database at /home/user/.local/share/Logos/module_data/zcash_wallet_core_module/w.sqlite"
            // The built-in Tor joining: the servers' badge says so, its longest words.
            fake.serverHealthJson = JSON.stringify({ overall: "offline", pending: false, servers: [], tor: { state: "connecting", progress: 45 } })
            scene.width = 290
        },
        function (v) {},
        function (v) { scene.narrowCheck("the Wallets screen, Node not set up, an error") ; fake.lastError = ""; v.torUseAnswered = true },
        function (v) {},
        function (v) {
            scene.narrowCheck("the Wallets screen")
            scene.dialogNames.slice(0, 4).forEach(function (n) { find(n).open() })
        },
        function (v) {},
        function (v) { ["openWalletSheet", "createWalletSheet", "restoreWalletSheet", "networkSheet"].forEach(function (n) { scene.dialogCheck(n, true) }) },
        function (v) { scene.Overlay.overlay.width = 360; vis("networkPicker").popup.open() },
        function (v) {},
        function (v) {
            var p = vis("networkPicker")
            expect("in a phone-wide window the network picker is a sheet", [p.popup.visible, p.sheet], [true, true])
            p.popup.close()
            scene.Overlay.overlay.width = scene.width
            scene.seedWallet()
        },
        function (v) { v.selectTab(0) },
        function (v) {},
        function (v) { scene.narrowCheck("Home"); v.selectTab(1); vis("sendRecipientField").text = "t1Rv4exT7bqhZqi2j7xz8bUHDMxwosrjADU" },
        function (v) {},
        function (v) { scene.narrowCheck("Send"); v.selectTab(2) },
        function (v) {},
        function (v) { scene.narrowCheck("Receive, shielded"); find("receiveTabs").currentIndex = 1 },
        function (v) {},
        function (v) { scene.narrowCheck("Receive, transparent"); v.selectTab(3); v.migrationGroupOpen = true; v.openTx = "9f2c41b7a85e0d6c3f1b2a4e6d8c0b9a7f5e3d1c2b4a6f8e0d2c4b6a8f0e2d4c" },
        function (v) {},
        function (v) { scene.narrowCheck("Activity"); v.selectTab(4); v.secretKind = "ufvk"; v.shownSecret = "uview1" + "q".repeat(200) },
        function (v) {},
        function (v) { scene.narrowCheck("Settings, with a viewing key shown"); v.hideSecret()
                       fake.migrationJson = JSON.stringify({ status: "in_progress", id: "run1", migratable: 500000000, migrated: 200000000, transactions: 12, mined: 5 })
                       v.selectTab(0) },
        function (v) {},
        function (v) {
            scene.narrowCheck("Home, a migration under way")
            scene.dialogNames.slice(4).forEach(function (n) { find(n).open() })
        },
        function (v) {},
        function (v) { scene.dialogNames.slice(4).forEach(function (n) { scene.dialogCheck(n, true) }) },
        function (v) {
            fake.sendStatusJson = JSON.stringify({ state: "previewed", requester: "zcash_wallet_ui_backend", ttlSecs: 95, preview: {
                recipients: [{ address: "u1" + "x".repeat(140), pool: "orchard", amount: 150000000, amountZec: "1.5", memo: "Thanks for the coffee" }],
                change: [{ pool: "orchard", amount: 1084000000, amountZec: "10.84" }], changeTotalZec: "10.84", fee: 10000, feeZec: "0.0001",
                amountMadePublic: 0, amountMadePublicZec: "0", spentFromZec: { orchard: "12.3401" }, expiryHeight: 3050040 } })
            fake.sendRequestId = "req1"
            fake.migrationPlanJson = JSON.stringify({ migratingZec: "5", feeTotalZec: "0.0012", amountsMadePublicZec: ["1", "1", "1", "1", "1"],
                transfers: 5, preparationTransactions: 1, firstBroadcast: 1764800000, lastBroadcast: 1765400000, expiresAt: 1764900000,
                schedule: [{ broadcastHeight: 3050100, expiryHeight: 3050200 }], digest: "d1" })
            find("reviewSheet").open(); find("migrationReviewSheet").open()
        },
        function (v) {},
        function (v) { ["reviewSheet", "migrationReviewSheet"].forEach(function (n) { scene.dialogCheck(n, true) })
                       fake.sendRequestId = ""; fake.sendStatusJson = "{}"; fake.migrationPlanJson = "" },
        // ---- a run that would still be broadcasting when a network upgrade activates ----
        function (v) {
            fake.migrationPlanJson = JSON.stringify({ migratingZec: "5", feeTotalZec: "0.0012", amountsMadePublicZec: ["1"],
                transfers: 1, preparationTransactions: 0, firstBroadcast: 1764800000, lastBroadcast: 1764800000, expiresAt: 1764900000,
                schedule: [{ broadcastHeight: 3684900, expiryHeight: 3684990 }], digest: "d3",
                crossesNu7: false, nu7Height: null, crossesUpgrade: "Nu8", upgradeHeight: 3685000 })
        },
        function (v) {
            expect("a run crossing NU8 names it and can't be approved",
                   [shown("migrationUpgradeNotice"), prop("migrationUpgradeNotice", "title"), prop("approveMigrationButton", "enabled")],
                   [true, "NU8 activates during this run", false])
            // An older wallet core says only crossesNu7.
            fake.migrationPlanJson = JSON.stringify({ migratingZec: "5", feeTotalZec: "0.0012", amountsMadePublicZec: ["1"],
                transfers: 1, preparationTransactions: 0, firstBroadcast: 1764800000, lastBroadcast: 1764800000, expiresAt: 1764900000,
                schedule: [{ broadcastHeight: 3050100, expiryHeight: 3050200 }], digest: "d4", crossesNu7: true, nu7Height: 3050150 })
        },
        function (v) {
            expect("...and an older core's crossesNu7 still shows NU7",
                   [shown("migrationUpgradeNotice"), prop("migrationUpgradeNotice", "title"), prop("approveMigrationButton", "enabled")],
                   [true, "NU7 activates during this run", false])
            fake.migrationPlanJson = JSON.stringify({ migratingZec: "5", feeTotalZec: "0.0012", amountsMadePublicZec: ["1"],
                transfers: 1, preparationTransactions: 0, firstBroadcast: 1764800000, lastBroadcast: 1764800000, expiresAt: 1764900000,
                schedule: [{ broadcastHeight: 3050100, expiryHeight: 3050200 }], digest: "d5", crossesNu7: false, crossesUpgrade: null })
        },
        function (v) {
            expect("...and a run that crosses none has no notice and can be approved",
                   [shown("migrationUpgradeNotice"), prop("approveMigrationButton", "enabled")], [false, true])
        },
        // ---- the migration review while its approval signs ----
        function (v) {
            fake.migrationPlanJson = JSON.stringify({ migratingZec: "5", feeTotalZec: "0.0012", amountsMadePublicZec: ["1"],
                transfers: 1, preparationTransactions: 0, firstBroadcast: 1764800000, lastBroadcast: 1764800000, expiresAt: 1764900000,
                schedule: [{ broadcastHeight: 3050100, expiryHeight: 3050200 }], digest: "d2" })
            fake.migrationJobKind = "approve"
        },
        function (v) {
            expect("the migration review stays while its approval signs: Cancel is off",
                   [shown("migrationReviewSheet"), prop("dismissMigrationPlanButton", "enabled"), prop("approveMigrationButton", "text")],
                   [true, false, "Signing…"])
            fake.migrationJobKind = ""
        },
        function (v) {
            expect("...and on once the approval settles", prop("dismissMigrationPlanButton", "enabled"), true)
            // The backend keeps the plan when its approval began before the view heard of it.
            fake.keepPlan = true
            click("dismissMigrationPlanButton")
        },
        // Past the sheet's close animation, so a close would show.
        function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {},
        function (v) {
            expect("a Cancel the backend refuses keeps the migration review", shown("migrationReviewSheet"), true)
            fake.keepPlan = false
            click("dismissMigrationPlanButton")
        },
        function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {}, function (v) {},
        function (v) {
            expect("...and one it takes closes it", shown("migrationReviewSheet"), false)
            fake.migrationPlanJson = ""
        },
        // ---- a desktop's width again: dialogs in place, not sheets ----
        function (v) { scene.width = 1280 },
        function (v) {},
        function (v) {
            scene.narrowCheck("Home on a desktop")
            scene.dialogNames.forEach(function (n) { find(n).open() })
        },
        function (v) {},
        function (v) { scene.dialogNames.forEach(function (n) { scene.dialogCheck(n, false) }) },
        function (v) {
            click("networkSettingsButton")
        },
        function (v) {
            click("sourceOwn")
        },
        function (v) {
            fake.localNodeJson = JSON.stringify({
                available: true, network: "mainnet", module: "zakurad_module",
                status: { state: "running", network: "mainnet", height: 200, estimatedHeight: 200, peers: 6,
                          pruned: true, storageMode: "pruned", lowestRetainedHeight: 190 }
            })
            click("providerZakuraButton")
            expect("provider button selects zakurad_module", fake.last("setLocalNodeModule"), ["setLocalNodeModule", "zakurad_module"])
        },
        function (v) {
            expect("Zakura pruned notice shows retention height", shownAny("localNodePrunedLine"), true)
            expect("pruned history stays off the public servers until allowed", prop("prunedFallbackSwitch", "checked"), false)
            expect("no lookup warning while it is off", shownAny("prunedFallbackNote"), false)
            click("prunedFallbackSwitch")
            expect("the switch asks the backend", fake.last("setPrunedFallback"), ["setPrunedFallback", true])
        },
        function (v) {
            expect("allowed: the switch is on", prop("prunedFallbackSwitch", "checked"), true)
            expect("allowed: the lookup warning shows", shownAny("prunedFallbackNote"), true)
            expect("Zakura status line names Zakura", String(prop("localNodeState", "text")).indexOf("Zakura") === 0, true)
            vis("manageLocalNodeButton").clicked()
            expect("Open Zakura asks zcash.zakura.configure through the backend", fake.last("askZakuraConfigure"), ["askZakuraConfigure", "mainnet"])
            expect("...and so does the sending note", v.ownSendsNote.indexOf("Zakura in Logos") >= 0, true)
            click("providerAutoButton")
        },
        function (v) {
            fake.localNodeJson = JSON.stringify({ available: false, network: "mainnet", module: "zebrad_module", nodes: [],
                                                  error: "neither zebrad_module nor zakurad_module is loaded" })
        },
        function (v) {
            expect("Auto with no node app: no module names, both apps named", prop("localNodeDetail", "text"),
                   "The Zcash Zebra Node or Zcash Zakura Node app installs and runs one.")
            expect("...and either node in the sending note", v.ownSendsNote.indexOf("Zebra or Zakura in Logos") >= 0, true)
            click("sourcePublic")
            v.closeSheets()
        }
    ]
    property int step: 0
    Timer {
        id: driver
        interval: 30
        repeat: true
        onTriggered: {
            var v = view.item
            try { scene.steps[scene.step](v) } catch (e) { bad.push("step " + scene.step + " threw " + e + " at line " + e.lineNumber) }
            scene.step += 1
            if (scene.step >= scene.steps.length) {
                driver.stop()
                console.log(bad.length ? "STATES-FAIL " + bad.join("; ") : "STATES-OK " + scene.steps.length + " steps")
                Qt.quit()
            }
        }
    }

    Loader {
        id: view
        anchors.fill: parent
        source: "../qml/ZcashWalletView.qml"
        onStatusChanged: {
            if (status === Loader.Error) { console.log("STATES-FAIL load"); Qt.quit(); return }
            if (status === Loader.Ready) driver.start()
        }
    }
}
