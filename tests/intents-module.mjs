// Both ways through intents_module, and only through it. The fixture app eth_wallet_intent_probe
// (tests/fixtures/intent-probe) asks this wallet's backend, eth_wallet_ui_backend, for
// evm.transactions.send, and provides the intents the wallet asks for, answering as each test
// tells it. ui-tests open it beside this app with --intents-attention interactive (see
// flake.nix): Basecamp opens a request only soon after a click in the asking app's screen, so
// each ask follows one, as a person's would; the chooser then offers the provider, and it is
// picked.
// A test profile holds no account, so the wallet refuses a send as busy, with why, and puts
// nothing on screen. intents_module passes `failed` for a code it does not know, and a refusal's
// data not at all, so the wallet's word and its reason are read from its log line. Asking a
// signer needs a send waiting on one, which a profile with no account can't make:
// doctests/test_asks.cpp and probe_intents.qml cover it. The last test restarts intents_module.
// Run with `nix run .#ui-tests`.
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "eth_wallet_ui";
const PROBE = "eth_wallet_intent_probe";

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

// Evaluated in the context of the object, so the ids of its file resolve.
async function evalOn(app, objectName, expression) {
  const match = ((await app.findByProperty("objectName", objectName)).matches ?? [])[0];
  if (!match) throw new Error(`no ${objectName}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}
const probe = (app, expression) => evalOn(app, "probe.root", expression);

// Basecamp's sidebar anchors live in its own engine, where `backend` is.
const visibleApp = (app) => evalOn(app, `sidebar.app.${PROBE}`, "backend.currentVisibleApp");

// `target`: an objectName, or { text } for an item showing that text.
async function click(app, target) {
  const [prop, value] = typeof target === "string" ? ["objectName", target] : ["text", target.text];
  const match = ((await app.findByProperty(prop, value)).matches ?? [])[0];
  if (!match) throw new Error(`no ${JSON.stringify(target)}`);
  await app.inspector.send("click", { objectId: match.id });
}

// Somewhere in the wallet that does nothing when clicked: its subtitle.
const WALLET_TEXT = { text: "Your Ethereum accounts, tokens and activity." };

// `name` in front, then a click in its screen (`where`, somewhere that does nothing): the
// next request its backend makes opens.
async function clickIn(app, name, where) {
  if (await visibleApp(app) !== name) {
    await click(app, `sidebar.app.${name}`);
    await app.waitFor(async () => {
      if (await visibleApp(app) !== name) throw new Error(await visibleApp(app));
    }, { timeout: 10000, interval: 250, description: `${name} in front` });
  }
  await click(app, where);
}

// The probe asks; the chooser offers the wallet, and it is picked; the probe's answer.
async function ask(app, intent, params) {
  await clickIn(app, PROBE, "probe.root");
  await probe(app, `backend.ask(${JSON.stringify(intent)}, ${JSON.stringify(JSON.stringify(params))})`);
  // From the chooser's Open button: an item inside its file, where the file's ids resolve.
  await app.waitFor(async () => {
    const shown = await evalOn(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName, offered: d.providers.map(function (p) { return p.moduleName }) })`);
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== intent || !s.offered.includes(APP))
      throw new Error(`${shown}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: `the chooser for ${intent} offering the wallet` });
  await evalOn(app, "intentChooserConfirm", `d.answer("${APP}")`);
  let outcome = "";
  await app.waitFor(async () => {
    outcome = await probe(app, "backend.outcome");
    if (outcome === "asking" || outcome === "waiting") throw new Error(outcome);
  }, { timeout: 20000, interval: 250, description: `the answer to ${intent}` });
  return { outcome, data: JSON.parse(await probe(app, "backend.data")) };
}

// The wallet asks (`expression`, in its view's context, or a click on `expression.button`); the
// chooser offers the probe, which is picked; then the state the backend published under `prop`,
// once it is no longer under way.
async function walletAsks(app, intent, expression, prop) {
  const before = await probe(app, "backend.delivered");
  if (expression.button) {
    await clickIn(app, APP, expression.button);
  } else {
    await clickIn(app, APP, WALLET_TEXT);
    await evalOn(app, "ethWalletRoot", expression);
  }
  await app.waitFor(async () => {
    const shown = await evalOn(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName, offered: d.providers.map(function (p) { return p.moduleName }) })`);
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== intent || !s.offered.includes(PROBE))
      throw new Error(`${shown}; the wallet: ${await evalOn(app, "ethWalletRoot", `root.backend.${prop}`)}`);
  }, { timeout: 20000, interval: 250, description: `the chooser for ${intent} offering the probe` });
  await evalOn(app, "intentChooserConfirm", `d.answer("${PROBE}")`);
  let state = {};
  await app.waitFor(async () => {
    state = JSON.parse(await evalOn(app, "ethWalletRoot", `root.backend.${prop}`));
    if (state.state === "asking" || state.state === "waiting") throw new Error(JSON.stringify(state));
  }, { timeout: 20000, interval: 250, description: `the answer to ${intent}` });
  if (await probe(app, "backend.delivered") !== before + 1) throw new Error("the probe was not asked once");
  const delivered = JSON.parse(await probe(app, "backend.lastJson"));
  if (delivered.intent !== intent) throw new Error(`the probe got ${delivered.intent}`);
  if (delivered.requester !== `${APP}_backend`) throw new Error(`asked by ${delivered.requester}, not the wallet's backend`);
  return { state, delivered };
}

// intents_module's process, by the plugin it maps, as Basecamp's own tests find it. Linux only.
function intentsModulePid() {
  for (const entry of readdirSync("/proc")) {
    if (!/^\d+$/.test(entry)) continue;
    let maps = "";
    try { maps = readFileSync(`/proc/${entry}/maps`, "utf8"); } catch { continue; }
    if (maps.includes("intents_module_plugin")) return Number(entry);
  }
  return null;
}

test("intents: the wallet and the probe are up", async (app) => {
  await app.waitFor(async () => {
    if (await evalOn(app, "ethWalletRoot", "root.ready") !== true) throw new Error("the wallet");
    if (await probe(app, "ready") !== true) throw new Error("the probe");
  }, { timeout: 60000, interval: 500, description: "both views and their backends" });
});

test("intents: evm.transactions.send reaches the wallet's backend, which refuses it as busy with no account", async (app) => {
  const { outcome, data } = await ask(app, "evm.transactions.send", {
    purpose: "Probe a send",
    calls: [{ to: "0x68b3465833fb72A70ecDF485E0e4C7bD8665Fc45", value: "0", label: "Probe" }],
  });
  if (outcome !== "error: failed") throw new Error(`the probe got ${outcome} ${JSON.stringify(data)}`);
  const log = sessionLog();
  const said = log.split("\n").find((l) => l.includes(`${APP}: evm.transactions.send from eth_wallet_intent_probe`));
  if (!said || !said.includes("refused: busy") || !said.includes("no account"))
    throw new Error(`the backend did not say it refused evm.transactions.send as busy, and why: ${said}`);
  const dropped = log.split("\n").find((l) => l.includes(`dropped a response from ${APP}_backend`));
  if (dropped) throw new Error(dropped);
  if (await evalOn(app, "ethWalletRoot", "root.intentSendOpen") !== false)
    throw new Error("a review opened for a send the wallet refused");
});

test("intents: Basecamp brings the wallet up for a delivery made from another app", async (app) => {
  const { outcome } = await ask(app, "evm.transactions.send", {
    purpose: "Probe a send from the front",
    calls: [{ to: "0x68b3465833fb72A70ecDF485E0e4C7bD8665Fc45", value: "0", label: "Probe" }],
  });
  if (outcome !== "error: failed") throw new Error(`the probe got ${outcome}`);
  const shown = await visibleApp(app);
  if (shown !== APP) throw new Error(`${shown} in front, not the wallet that was asked`);
});

test("intents: a request with no click before it waits, unseen", async (app) => {
  await clickIn(app, APP, WALLET_TEXT);
  await new Promise((r) => setTimeout(r, 2500));
  await evalOn(app, "ethWalletRoot", `root.askFor("evm.rpc.configure", "Nothing on this device offers to change them.")`);
  for (let i = 0; i < 8; ++i) {
    await new Promise((r) => setTimeout(r, 500));
    const s = JSON.parse(await evalOn(app, "ethWalletRoot", "root.backend.handoffJson"));
    if (s.state !== "waiting" && s.state !== "asking") throw new Error(JSON.stringify(s));
    const chooser = ((await app.findByProperty("objectName", "intentChooserConfirm")).matches ?? [])[0];
    if (chooser && await evalOn(app, "intentChooserConfirm", "root.visible") === true)
      throw new Error("it opened with no click");
  }
});

test("intents: the wallet asks for evm.accounts.manage from its button, and a refusal is said in words", async (app) => {
  await probe(app, `backend.setAnswer("evm.accounts.manage", false, "failed")`);
  const { state } = await walletAsks(app, "evm.accounts.manage", { button: "manageAccountsButton" }, "handoffJson");
  if (state.state !== "error" || state.error !== "failed") throw new Error(JSON.stringify(state));
  const note = await evalOn(app, "ethWalletRoot", "root.intentNote");
  if (note !== "That request did not go through (failed).") throw new Error(`the note: ${note}`);
});

test("intents: the wallet asks for evm.rpc.configure, and a taken hand-off leaves no note", async (app) => {
  await probe(app, `backend.setAnswer("evm.rpc.configure", true, "")`);
  const { state } = await walletAsks(app, "evm.rpc.configure",
    `root.askFor("evm.rpc.configure", "Nothing on this device offers to change them.")`, "handoffJson");
  if (state.state !== "ok") throw new Error(JSON.stringify(state));
  if (await evalOn(app, "ethWalletRoot", "root.intentNote") !== "") throw new Error("a note after a hand-off that went through");
});

test("intents: the wallet asks for wallets.unlock with the locked wallets", async (app) => {
  await probe(app, `backend.setAnswer("wallets.unlock", true, "")`);
  const { state, delivered } = await walletAsks(app, "wallets.unlock", `root.unlockWallets(["seed_1"])`, "unlockJson");
  if (JSON.stringify(delivered.params) !== JSON.stringify({ seeds: ["seed_1"] }))
    throw new Error(`the probe got ${JSON.stringify(delivered.params)}`);
  if (state.state !== "ok") throw new Error(JSON.stringify(state));
  const dropped = sessionLog().split("\n").find((l) => l.includes(`dropped a response from ${PROBE}_backend`));
  if (dropped) throw new Error(dropped);
});

// Last: Basecamp loads intents_module again, and the requests it held are gone with it.
test("intents: a request intents_module held ends as failed when it starts over", async (app) => {
  await probe(app, `backend.setAnswer("evm.token_lists.configure", false, "hold")`);
  const before = await probe(app, "backend.delivered");
  await clickIn(app, APP, WALLET_TEXT);
  await evalOn(app, "ethWalletRoot",
    `root.askFor("evm.token_lists.configure", "Nothing on this device offers to change them.")`);
  await app.waitFor(async () => {
    const shown = await evalOn(app, "intentChooserConfirm", "JSON.stringify({ visible: root.visible, intent: d.intentName })");
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== "evm.token_lists.configure") throw new Error(shown);
  }, { timeout: 20000, interval: 250, description: "the chooser for evm.token_lists.configure" });
  await evalOn(app, "intentChooserConfirm", `d.answer("${PROBE}")`);
  await app.waitFor(async () => {
    if (await probe(app, "backend.delivered") !== before + 1) throw new Error("not delivered yet");
    const s = JSON.parse(await evalOn(app, "ethWalletRoot", "root.backend.handoffJson"));
    if (s.state !== "waiting") throw new Error(JSON.stringify(s));
  }, { timeout: 20000, interval: 250, description: "the probe holding the request" });

  const pid = intentsModulePid();
  if (!pid) throw new Error("no intents_module process");
  process.kill(pid, "SIGKILL");
  let state = {};
  await app.waitFor(async () => {
    state = JSON.parse(await evalOn(app, "ethWalletRoot", "root.backend.handoffJson"));
    if (state.state === "waiting") throw new Error("still waiting");
  }, { timeout: 60000, interval: 500, description: "the held request to end" });
  if (state.state !== "error" || state.error !== "failed" || state.intent !== "evm.token_lists.configure")
    throw new Error(JSON.stringify(state));
  const note = await evalOn(app, "ethWalletRoot", "root.intentNote");
  if (note !== "That request did not go through (failed).") throw new Error(`the note: ${note}`);
  if (!sessionLog().includes(`${APP}: intents_module started over`))
    throw new Error("the backend did not say intents_module started over");
});

run();
