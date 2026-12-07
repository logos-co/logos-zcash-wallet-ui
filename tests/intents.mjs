// intents_module delivers this app's intents to its backend, zcash_wallet_ui_backend. The fixture
// app zcash_intent_probe (tests/fixtures/intent-probe) asks for each from its own backend; the
// chooser offers the Zcash wallet, it is picked, and the probe reads the answer. The other way
// round, the wallet's backend asks for tor.manage and zcash.node.configure, the probe answers them,
// and the view shows the outcome. ui-tests open the probe beside this app with
// --intents-attention immediate (see flake.nix), so a request opens without a click. Run with
// `nix run .#ui-tests`.
import { execFileSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "zcash_wallet_ui";
const PROBE = "zcash_intent_probe";

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

// This run's intents_module: among the processes under this test's own (it starts Basecamp, which
// starts the modules), the one whose command line names it or, on Linux, that loaded its plugin.
function intentsModulePid() {
  const rows = execFileSync("ps", ["-ww", "-A", "-o", "pid=", "-o", "ppid=", "-o", "command="], { encoding: "utf8" })
    .split("\n").map((line) => line.trim().match(/^(\d+)\s+(\d+)\s+(.*)$/)).filter(Boolean)
    .map(([, pid, ppid, command]) => ({ pid: Number(pid), ppid: Number(ppid), command }));
  const ours = new Set([process.pid]);
  for (let grew = true; grew;) {
    grew = false;
    for (const r of rows) if (!ours.has(r.pid) && ours.has(r.ppid)) { ours.add(r.pid); grew = true; }
  }
  const loaded = (pid) => {
    try { return readFileSync(`/proc/${pid}/maps`, "utf8").includes("intents_module_plugin"); } catch { return false; }
  };
  const found = rows.find((r) => r.pid !== process.pid && ours.has(r.pid)
    && (r.command.includes("intents_module") || loaded(r.pid)));
  return found ? found.pid : null;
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
const wallet = (app, expression) => evalOn(app, "zcashWalletRoot", expression);

// The chooser for `intent` offers `provider`, and it is picked.
async function choose(app, intent, provider) {
  // From the chooser's Open button: an item inside its file, where the file's ids resolve.
  await app.waitFor(async () => {
    const shown = await evalOn(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName, offered: d.providers.map(function (p) { return p.moduleName }) })`);
    const s = JSON.parse(shown);
    if (!s.visible || s.intent !== intent || !s.offered.includes(provider))
      throw new Error(`${shown}; the probe: ${await probe(app, "backend.outcome")}`);
  }, { timeout: 20000, interval: 250, description: `the chooser for ${intent} offering ${provider}` });
  await evalOn(app, "intentChooserConfirm", `d.answer("${provider}")`);
}

// The probe asks; the chooser offers the Zcash wallet, and it is picked.
async function ask(app, intent, params) {
  await probe(app, `backend.ask(${JSON.stringify(intent)}, ${JSON.stringify(JSON.stringify(params))})`);
  await choose(app, intent, APP);
}

// The wallet's view asks its backend (`call`); the probe is picked and answers `error` ("" is ok).
async function walletAsks(app, intent, call, error) {
  await probe(app, `backend.answerWith(${JSON.stringify(error)})`);
  await wallet(app, call);
  await choose(app, intent, PROBE);
}

// What the probe was delivered, once it is `intent`.
async function delivered(app, intent) {
  let d = {};
  await app.waitFor(async () => {
    d = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}");
    if (d.intent !== intent) throw new Error(JSON.stringify(d));
  }, { timeout: 20000, interval: 250, description: `${intent} delivered to the probe` });
  return d;
}

// Whether a chooser for `intent` is up.
async function chooserFor(app, intent) {
  try {
    const s = JSON.parse(await evalOn(app, "intentChooserConfirm",
      `JSON.stringify({ visible: root.visible, intent: d.intentName })`));
    return s.visible === true && s.intent === intent;
  } catch {
    return false;
  }
}

// The probe's answer, once it has one.
async function answer(app, intent) {
  let outcome = "";
  await app.waitFor(async () => {
    outcome = await probe(app, "backend.outcome");
    if (outcome === "asking" || outcome === "waiting") throw new Error(outcome);
  }, { timeout: 20000, interval: 250, description: `the answer to ${intent}` });
  return outcome;
}

test("intents: the wallet and the probe are up", async (app) => {
  await app.waitFor(async () => {
    if (await wallet(app, "root.ready") !== true) throw new Error("the wallet");
    if (await probe(app, "ready") !== true) throw new Error("the probe");
  }, { timeout: 60000, interval: 500, description: "both views and their backends" });
});

test("intents: zcash.accounts.manage is answered by the wallet's backend", async (app) => {
  await ask(app, "zcash.accounts.manage", {});
  const outcome = await answer(app, "zcash.accounts.manage");
  if (outcome !== "ok") throw new Error(`the probe got ${outcome}`);
  if (!sessionLog().includes(`${APP}: zcash.accounts.manage for`))
    throw new Error("the backend did not say it took zcash.accounts.manage");
});

test("intents: zcash.wallet.unlock naming no wallet is a bad request", async (app) => {
  await ask(app, "zcash.wallet.unlock", { wallet: "" });
  const outcome = await answer(app, "zcash.wallet.unlock");
  if (outcome !== "error: bad_request") throw new Error(`the probe got ${outcome}`);
  if (!/zcash\.wallet\.unlock for zcash_intent_probe\S* names no wallet/.test(sessionLog()))
    throw new Error("the backend did not say why it refused");
  if (await wallet(app, "d.unlockPending") !== false) throw new Error("the view shows an unlock waiting");
});

test("intents: zcash.wallet.unlock waits on screen, and closing the sheet answers cancelled", async (app) => {
  await ask(app, "zcash.wallet.unlock", { wallet: "asked-for" });
  await app.waitFor(async () => {
    const s = JSON.parse(await wallet(app,
      `JSON.stringify({ backend: root.backend.unlockWallet, pending: d.unlockPending, name: openNameField.text })`));
    if (s.backend !== "asked-for" || !s.pending || s.name !== "asked-for") throw new Error(JSON.stringify(s));
  }, { timeout: 20000, interval: 250, description: "the backend to hold the unlock, and the view to show it" });
  if (await probe(app, "backend.outcome") !== "waiting") throw new Error("answered before the person decided");
  // A close for a request the sheet no longer shows leaves this one waiting.
  await wallet(app, 'root.backend.dismissUnlock("an-earlier-request")');
  await new Promise((r) => setTimeout(r, 1500));
  if (await probe(app, "backend.outcome") !== "waiting") throw new Error("a close for another request answered this one");
  // A fresh profile has not saved Node for this network yet, and the unlock waits for that
  // (ci/states.qml drives it). Saved, the open sheet shows.
  await wallet(app, "root.torUseAnswered = true");
  await app.waitFor(async () => {
    if (await wallet(app, "openWalletSheet.opened") !== true) throw new Error("not open");
    if (await evalOn(app, "unlockAskedLine", "visible") !== true) throw new Error("no line saying another app asked");
  }, { timeout: 10000, interval: 250, description: "the open sheet, saying another app asked" });
  await wallet(app, "openWalletSheet.close()");
  const outcome = await answer(app, "zcash.wallet.unlock");
  if (outcome !== "error: cancelled") throw new Error(`the probe got ${outcome}`);
  await app.waitFor(async () => {
    if (await wallet(app, "d.unlockPending") !== false) throw new Error("still pending");
  }, { timeout: 10000, interval: 250, description: "the view to forget the unlock" });
});

test("intents: Manage Tor asks tor.manage from the wallet's backend", async (app) => {
  await walletAsks(app, "tor.manage", "root.manageTor()", "");
  const d = await delivered(app, "tor.manage");
  if (!String(d.requester).startsWith(APP)) throw new Error(`asked by ${d.requester}`);
  await app.waitFor(async () => {
    if (!sessionLog().includes(`${APP}: tor.manage asked: ok`)) throw new Error("not settled");
  }, { timeout: 20000, interval: 250, description: "the backend to see tor.manage answered" });
  if (await wallet(app, "root.torNote") !== "") throw new Error(`the view says ${await wallet(app, "root.torNote")}`);
});

test("intents: Open Zcash Zebra Node asks zcash.node.configure for the network on screen, and a failure shows", async (app) => {
  const network = await wallet(app, "root.activeNetwork");
  await walletAsks(app, "zcash.node.configure", "root.manageLocalNode()", "failed");
  const d = await delivered(app, "zcash.node.configure");
  if (d.params?.network !== network) throw new Error(`asked for ${JSON.stringify(d.params)}, the view is on ${network}`);
  await app.waitFor(async () => {
    const note = await wallet(app, "root.localNodeNote");
    if (note !== "That request did not go through (failed).") throw new Error(JSON.stringify(note));
  }, { timeout: 20000, interval: 250, description: "the view to say the request failed" });
});

// Asked twice before intents_module replies to the first: the first is withdrawn, not left open,
// so the probe is handed one request and no chooser is left behind.
test("intents: Manage Tor twice before the first is taken withdraws the first", async (app) => {
  const before = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}").n ?? 0;
  await probe(app, `backend.answerWith("hold")`);
  await wallet(app, "root.manageTor(); root.manageTor()");
  // The probe is picked in whichever chooser shows, until it is handed one.
  await app.waitFor(async () => {
    const d = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}");
    if (d.intent === "tor.manage" && d.n > before) return;
    if (await chooserFor(app, "tor.manage")) await evalOn(app, "intentChooserConfirm", `d.answer("${PROBE}")`);
    throw new Error(JSON.stringify(d));
  }, { timeout: 30000, interval: 500, description: "a tor.manage handed to the probe" });
  await new Promise((r) => setTimeout(r, 3000));
  if (await chooserFor(app, "tor.manage")) throw new Error("a chooser is still up: a request was left open");
  const n = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}").n;
  if (n !== before + 1) throw new Error(`the probe was handed ${n - before} requests`);
});

// Last: intents_module does not come back with what it held.
test("intents: an ask intents_module held ends as failed when it starts over", async (app) => {
  const before = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}").n ?? 0;
  await walletAsks(app, "tor.manage", "root.manageTor()", "hold");
  await app.waitFor(async () => {
    const d = JSON.parse((await probe(app, "backend.deliveredJson")) || "{}");
    if (d.intent !== "tor.manage" || !(d.n > before)) throw new Error(JSON.stringify(d));
  }, { timeout: 20000, interval: 250, description: "tor.manage delivered to the probe, and held" });
  if (await wallet(app, "root.torNote") !== "") throw new Error("ended before intents_module went");
  const pid = intentsModulePid();
  if (!pid) throw new Error("no intents_module process under this test");
  process.kill(pid, "SIGKILL");
  await app.waitFor(async () => {
    const note = await wallet(app, "root.torNote");
    if (note !== "That request did not go through (failed).") throw new Error(JSON.stringify(note));
  }, { timeout: 30000, interval: 500, description: "the held ask to end as failed" });
  // The log reaches the file by another way than the view, and may come a little later.
  await app.waitFor(async () => {
    if (!sessionLog().includes(`${APP}: intents_module started over`)) throw new Error("not in the log");
  }, { timeout: 10000, interval: 250, description: "the backend to say intents_module started over" });
});

run();
