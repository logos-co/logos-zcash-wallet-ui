// At a phone's width the wallet is one column and nothing on it reaches past the view's right
// edge or the edge of the box it sits in; its dialogs are sheets across the bottom and its
// dropdowns, menus and selects open as sheets in a phone-wide window. Widened again, the
// header is one line and none of them is a sheet. A test profile holds no account, so what
// shows is the header and where accounts come from; every other screen is measured with
// accounts and data in doctests/probe_narrow_width.qml. Every test file shares one window
// size, so this narrows the view itself. Run with `nix run .#ui-tests`.
import { resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

// What the app gets in a 390 px window beside Basecamp's sidebar.
const PHONE = 290;

// Evaluated in the context of the object, so the view's ids resolve.
async function evalOn(app, objectName, expression) {
  const match = ((await app.findByProperty("objectName", objectName)).matches ?? [])[0];
  if (!match) throw new Error(`no ${objectName}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(res.error);
  return res.result;
}
const view = (app, expression) => evalOn(app, "ethWalletRoot", expression);

async function until(app, expression, description, timeout = 15000) {
  let last;
  await app.waitFor(async () => {
    last = await view(app, expression);
    if (last !== true) throw new Error(`${expression}: ${last}`);
  }, { timeout, interval: 250, description });
}

// The outermost visible items whose right edge passes `top`'s, or the right edge of the
// bordered box they sit in: a frame, a field. A sideways scroller's content is its own.
const pastTheEdge = (top) => `(function () {
  var out = [], top = ${top};
  function name(it) {
    return (it.objectName ? it.objectName + " " : "")
         + String(it).replace(/\\(0x.*$/, "").replace(/_QMLTYPE_\\d+/, "");
  }
  function bordered(it) {
    if (it.border !== undefined && it.border !== null && it.border.width > 0) return true;
    var bg = it.backgroundItem;
    return bg !== undefined && bg !== null && bg.border !== undefined && bg.border.width > 0;
  }
  function walk(it, limit, box) {
    if (!it || !it.visible || it.width <= 0) return;
    var right = it.mapToItem(null, 0, 0).x + it.width;
    if (right > limit + 1) {
      out.push(name(it) + " to " + Math.round(right) + " past " + box + " at " + Math.round(limit));
      return;
    }
    if (it.contentWidth !== undefined && it.flickableDirection !== undefined && it.contentWidth > it.width + 1)
      return;
    var b = bordered(it);
    for (var i = 0; i < it.children.length; i++)
      walk(it.children[i], b ? right : limit, b ? name(it) : box);
  }
  walk(top, top.mapToItem(null, 0, 0).x + top.width, "the edge");
  return JSON.stringify(out);
})()`;

// Laid out again after a change, then nothing past the edge.
async function nothingPastTheEdge(app, top, what) {
  let past = [];
  await app.waitFor(async () => {
    past = JSON.parse(await view(app, pastTheEdge(top)));
    if (past.length) throw new Error(past.join(", "));
  }, { timeout: 5000, interval: 250, description: `${what} inside the view` });
}

async function narrow(app) {
  await view(app, `root.anchors.fill = undefined; root.width = ${PHONE}`);
  await until(app, `root.width === ${PHONE}`, "the view narrowed");
}
async function widen(app) {
  await view(app, "root.anchors.fill = root.parent");
  await until(app, "root.width > 800", "the view as wide as its window");
}

// The two dialogs a test profile can open; the others follow a send and are measured by
// doctests/probe_narrow_width.qml.
const DIALOGS = ["networkModal", "bookAddDialog"];
// The menus and selects of the pages behind the tabs.
const MENUS = ["tokenSortMenu", "toAccountsMenu"];
// By id: the view's ids resolve in its context, objectNames do not.
const SELECTS = ["sendNetworkPicker", "tokenPicker"];

test("narrow width: the wallet is up, with no account", async (app) => {
  await until(app, "root.ready && root.noAccounts", "the wallet, with nothing unlocked", 60000);
});

test("narrow width: the header and where accounts come from fit a phone", async (app) => {
  await narrow(app);
  await nothingPastTheEdge(app, "root", "the wallet");
  if (await evalOn(app, "walletHeader", "wrapped") !== true)
    throw new Error("the header's buttons are still beside the title");
});

// A dialog measures the page it sits in: a sheet across the bottom of a phone-wide one.
test("narrow width: the dialogs are sheets that fit a phone", async (app) => {
  for (const dialog of DIALOGS) {
    await view(app, `${dialog}.open()`);
    await until(app, `${dialog}.opened`, `${dialog} open`, 5000);
    if (await view(app, `${dialog}.sheet`) !== true) throw new Error(`${dialog} is not a sheet`);
    await nothingPastTheEdge(app, `${dialog}.contentItem.parent`, dialog);
    await view(app, `${dialog}.close()`);
    await until(app, `!${dialog}.visible`, `${dialog} closed`, 5000);
  }
});

// A menu or a select measures its window's overlay, so that is what is narrowed here.
const OVERLAY = `(function () {
  var top = root;
  while (top.parent) top = top.parent;
  for (var i = 0; i < top.children.length; i++)
    if (String(top.children[i]).indexOf("QQuickOverlay") === 0) return top.children[i];
  return null;
})()`;
const opener = (name) => (SELECTS.includes(name) ? `${name}.popup` : name);

async function openedSheet(app, name) {
  await view(app, `${opener(name)}.open()`);
  try {
    await app.waitFor(async () => {
      if (await view(app, `${opener(name)}.visible`) !== true) throw new Error("not open");
    }, { timeout: 5000, interval: 100, description: `${name} open` });
    return await view(app, `${name}.sheet`);
  } finally {
    await view(app, `${opener(name)}.close()`);
    await until(app, `!${opener(name)}.visible`, `${name} closed`, 5000);
  }
}

test("narrow width: in a phone-wide window the menus and selects are sheets", async (app) => {
  const full = await view(app, `${OVERLAY}.width`);
  if (!(full > 0)) throw new Error(`no overlay: ${full}`);
  await view(app, `${OVERLAY}.width = 360`);
  try {
    for (const name of [...MENUS, ...SELECTS])
      if (await openedSheet(app, name) !== true) throw new Error(`${name} is not a sheet`);
  } finally {
    await view(app, `${OVERLAY}.width = ${full}`);
  }
});

test("narrow width: widened again, the header is one line and nothing is a sheet", async (app) => {
  await widen(app);
  await app.waitFor(async () => {
    if (await evalOn(app, "walletHeader", "wrapped") !== false) throw new Error("wrapped");
  }, { timeout: 5000, interval: 250, description: "the header on one line" });
  await nothingPastTheEdge(app, "root", "the wide wallet");
  for (const dialog of DIALOGS) {
    await view(app, `${dialog}.open()`);
    await until(app, `${dialog}.opened`, `${dialog} open`, 5000);
    const sheet = await view(app, `${dialog}.sheet`);
    await view(app, `${dialog}.close()`);
    await until(app, `!${dialog}.visible`, `${dialog} closed`, 5000);
    if (sheet !== false) throw new Error(`${dialog} is a sheet on a wide page`);
  }
  for (const name of [...MENUS, ...SELECTS])
    if (await openedSheet(app, name) !== false) throw new Error(`${name} is a sheet in a wide window`);
});

run();
