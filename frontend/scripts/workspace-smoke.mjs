// Run against a disposable Chrome profile and a running local production gateway.
import assert from "node:assert/strict";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";

const [rawGateway, debuggerPort, screenshotDirectory, integrationFlag] = process.argv.slice(2);
assert.ok(rawGateway, "Expected gateway URL argument");
const gatewayUrl = new URL(rawGateway);
assert.equal(gatewayUrl.hostname, "127.0.0.1");
const gateway = gatewayUrl.origin;
const port = Number(debuggerPort);
assert.ok(Number.isInteger(port) && port >= 1 && port <= 65535, "Expected valid debugger port");
const targetResponse = await fetch("http://127.0.0.1:" + port + "/json/list");
assert.ok(targetResponse.ok, "Failed to query Chrome debugger targets: HTTP " + targetResponse.status);
const targets = await targetResponse.json();
assert.ok(Array.isArray(targets), "Expected array of debugger targets");
const target = targets.find(t => t.type === "page" && (t.url === "about:blank" || t.url.startsWith(gateway + "/")));
assert.ok(target, "Expected a dedicated blank or gateway tab");
if (screenshotDirectory) await mkdir(screenshotDirectory, { recursive: true });
const socket = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = reject; });
let seq = 0;
const pending = new Map();
const exceptions = [];
const httpFailures = new Map();
const consoleErrors = new Set();
const rejectAllPending = (reason) => {
  for (const [id, callback] of pending) {
    pending.delete(id);
    callback({ error: { message: reason } });
  }
};
socket.addEventListener("close", () => rejectAllPending("WebSocket closed"));
socket.addEventListener("error", () => rejectAllPending("WebSocket error"));
socket.onmessage = ({ data }) => {
  const message = JSON.parse(data);
  if (message.method === "Runtime.exceptionThrown") exceptions.push(message.params.exceptionDetails.text);
  if (message.method === "Network.responseReceived" && message.params.response.status >= 400) {
    const { status, url } = message.params.response;
    const key = status + " " + new URL(url).pathname;
    httpFailures.set(key, (httpFailures.get(key) ?? 0) + 1);
  }
  if (message.method === "Runtime.consoleAPICalled" && ["error", "warning"].includes(message.params.type)) {
    consoleErrors.add(message.params.args.map(arg => arg.value ?? arg.description).join(" "));
  }
  const callback = pending.get(message.id);
  if (callback) {
    pending.delete(message.id);
    callback(message);
  }
};
function send(method, params = {}) {
  const id = ++seq;
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      pending.delete(id);
      reject(Error(method + " timed out"));
    }, 5000);
    pending.set(id, message => {
      clearTimeout(timer);
      if (message.error) reject(Error(message.error.message)); else resolve(message.result);
    });
    socket.send(JSON.stringify({ id, method, params }));
  });
}
async function evaluate(expression) {
  const { result, exceptionDetails } = await send("Runtime.evaluate", { expression, returnByValue: true });
  if (exceptionDetails) throw Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
  return result.value;
}
const wait = ms => new Promise(resolve => setTimeout(resolve, ms));
async function until(expression) {
  for (let i = 0; i < 100; ++i) {
    if (await evaluate("Boolean(" + expression + ")")) return;
    await wait(50);
  }
  throw Error("Never observed " + expression);
}
// Use the real synthetic startup feed. No network fixtures or state-changing commands.
async function checkQuoteHistory() {
  const rows = 'document.querySelectorAll(".candle-history tbody tr")';
  const selectInstrument = async id => {
    await evaluate('(() => { const s = document.querySelector(".instrument-picker select"); s.value = ' +
      JSON.stringify(id) + '; s.dispatchEvent(new Event("change", { bubbles: true })); })()');
  };
  const selectInterval = async label => evaluate('Array.from(document.querySelectorAll(".history-intervals button"))' +
    '.find(button => button.textContent === ' + JSON.stringify(label) + ').click()');
  for (const width of [1440, 390, 320]) {
    await send("Emulation.setDeviceMetricsOverride", { width, height: 900, deviceScaleFactor: 1, mobile: false });
    await send("Page.navigate", { url: gateway + "/?workspace=charts" });
    await until(rows + '.length === 12 && document.querySelector(".chart-canvas canvas")');
    await until('document.querySelector(".chart-actions button")');
    assert.ok(await evaluate('document.querySelector(".history-meta").textContent.includes("SYNTHETIC")'));
    assert.equal(await evaluate(rows + '[0].lastElementChild.textContent'), "Final");
    assert.equal(await evaluate(rows + '[11].lastElementChild.textContent'), "Open");
    await evaluate('document.querySelector(".chart-panel summary").click()');
    assert.ok(await evaluate('document.querySelector(".candle-history").clientHeight > 0'));
    for (const interval of ["1 second", "1 minute"]) {
      if (interval === "1 minute") {
        await selectInterval(interval);
        await until(rows + '.length === 1 && document.querySelector(".chart-canvas canvas")');
        assert.deepEqual(await evaluate('Array.from(' + rows + '[0].cells, c => c.textContent).slice(1)'),
          ["₹100.85", "₹100.85", "₹100.35", "₹100.85", "12", "Open"]);
      }
      await until('document.querySelector(".chart-canvas canvas").width > 0');
      assert.ok(await evaluate('document.documentElement.scrollWidth <= document.documentElement.clientWidth'),
        "Chart overflow at " + width);
      if (screenshotDirectory) {
        await wait(200);
        const { data } = await send("Page.captureScreenshot", { format: "png" });
        await writeFile(join(screenshotDirectory, width + "-" + interval.replace(" ", "") + ".png"), Buffer.from(data, "base64"));
      }
    }
    await selectInstrument("9002");
    await until('document.querySelector(".chart-empty")?.textContent.includes("9002")');
    assert.equal(await evaluate(rows + ".length"), 0);
    assert.equal(await evaluate('document.querySelectorAll(".chart-canvas canvas").length'), 0);
    await selectInstrument("9001");
    await until(rows + '.length === 1 && document.querySelector(".chart-canvas canvas")');
    await selectInterval("1 second");
    await until(rows + '.length === 12 && document.querySelector(".chart-canvas canvas")');
    console.log(width + "px: both intervals, UTC table, idle instrument and selection recovery passed");
  }
  await send("Page.navigate", { url: gateway + "/?workspace=overview" });
  await until('document.querySelector("h1")?.textContent === "Overview" && Array.from(document.querySelectorAll("button")).some(b => b.textContent === "Show price history")');
  assert.equal(await evaluate(rows + ".length"), 0);
  await evaluate('Array.from(document.querySelectorAll("button")).find(b => b.textContent === "Show price history").click()');
  await until(rows + '.length === 12 && document.querySelector(".chart-canvas canvas")');
  await evaluate('Array.from(document.querySelectorAll("button")).find(b => b.textContent === "Hide history").click()');
  await until('!document.querySelector(".chart-panel")');
  await send("Page.navigate", { url: gateway + "/?workspace=instrument-workstation" });
  await until('document.querySelector("h1")?.textContent === "Instrument Workstation" && ' +
    rows + '.length === 12 && document.querySelector(".chart-canvas canvas")');
  assert.ok(await evaluate('document.documentElement.scrollWidth <= document.documentElement.clientWidth'));
  console.log("Overview opens and closes on demand. Instrument Workstation renders the same history.");
  assert.deepEqual([...httpFailures], []);
  assert.deepEqual([...consoleErrors], []);
  assert.deepEqual(exceptions, []);
}

try {
  await send("Runtime.enable");
  await send("Network.enable");
  if (integrationFlag === "--history") await checkQuoteHistory();
  else await checkWorkspaces();
} finally {
  socket.close();
}

async function checkWorkspaces() {
  await send("Page.navigate", { url: gateway });
  await until('document.querySelector(".workspace-picker select")');
  const palette = await evaluate('Object.fromEntries(["--quiet","--panel-raised","--amber","--warning-surface","--accent","--green","--on-green","--green-hover"].map(k => [k,getComputedStyle(document.documentElement).getPropertyValue(k).trim()]))');
  function luminance(hex) {
    assert.match(hex, /^#[0-9a-f]{6}$/i, "Expected 6-digit hex color, got: " + hex);
    const rgb = hex.slice(1).match(/../g).map(channel => parseInt(channel, 16) / 255)
      .map(v => v <= 0.04045 ? v / 12.92 : ((v + 0.055) / 1.055) ** 2.4);
    return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
  }
  for (const [fg, bg] of [["--quiet","--panel-raised"],["--amber","--warning-surface"],["#ffffff","--accent"],["--on-green","--green"],["--on-green","--green-hover"]]) {
    const light = [luminance(palette[fg] || fg), luminance(palette[bg])].sort((a,b) => b-a);
    assert.ok((light[0]+0.05)/(light[1]+0.05) >= 4.5, fg + " on " + bg + " lacks text contrast");
  }
  console.log("Secondary text, warning text and primary button contrast passed");
  // Each environment has its own navigation, including contextual system pages.
  const environments = {
    "Economy Sandbox": "Economy Sandbox",
    "Real Markets": "Overview",
    "Research Laboratory": "Strategy Lab",
  };
  async function selectOption(selector, value) {
    await evaluate('(() => { const s = document.querySelector(' + JSON.stringify(selector) + '); s.value = ' +
      JSON.stringify(value) + '; s.dispatchEvent(new Event("change", { bubbles: true })); })()');
  }
  async function switchEnvironment(environment) {
    if (await evaluate('document.querySelector(".environment-picker select").value') === environment) return;
    await selectOption(".environment-picker select", environment);
    await until('document.querySelector("h1")?.textContent === ' + JSON.stringify(environments[environment]));
  }
  const routeDurations = [];
  for (const width of [1920, 1440, 1280, 1024, 768, 390, 320]) {
    await send("Emulation.setDeviceMetricsOverride", { width, height: 900, deviceScaleFactor: 1, mobile: false });
    const visited = new Set();
    for (const environment of Object.keys(environments)) {
      await switchEnvironment(environment);
      const names = await evaluate('Array.from(document.querySelector(".workspace-picker select").options, o => o.value)');
      assert.ok(names.includes(environments[environment]));
      for (const name of names) {
        const value = JSON.stringify(name);
        const navigationStart = performance.now();
        await evaluate(width > 820
          ? 'document.querySelectorAll(".nav-item")[' + names.indexOf(name) + '].click()'
          : '(() => { const s = document.querySelector(".workspace-picker select"); s.value = ' + value + '; s.dispatchEvent(new Event("change", {bubbles:true})); })()');
        await until('document.querySelector("h1")?.textContent === ' + value);
        routeDurations.push(performance.now() - navigationStart);
        visited.add(name);
        await wait(75);
        const [actual, usable] = await evaluate("[document.documentElement.scrollWidth, document.documentElement.clientWidth]");
        if (actual > usable) console.log(await evaluate('Array.from(document.querySelectorAll("body *")).filter(e => e.getBoundingClientRect().right > document.documentElement.clientWidth && !e.closest(".table-scroll")).slice(0,10).map(e => e.className || e.tagName)'));
        assert.ok(actual <= usable, name + " overflows at " + width + "px (" + actual + ")");
        if (screenshotDirectory && (width === 1440 || width === 390)) {
          const { data } = await send("Page.captureScreenshot", { format: "png" });
          await writeFile(join(screenshotDirectory, width + "-" + environment.split(" ")[0] + "-" + name.replaceAll(/[^a-z]/gi, "") + ".png"), Buffer.from(data, "base64"));
        }
      }
    }
    assert.ok(visited.has("Benchmarks") && visited.has("Executions") && visited.has("Sandbox Exchange"));
    console.log(width + "px: " + visited.size + " distinct workspaces");
  }
  routeDurations.sort((a, b) => a - b);
  console.log("Route dispatch to observed heading, including debugger round trips (ms):", {median: Math.round(routeDurations[Math.floor(routeDurations.length / 2)]), p95: Math.round(routeDurations[Math.floor(routeDurations.length * .95)])});
  console.log("Gateway responses before fixture checks:", Object.fromEntries(httpFailures));
  console.log("Console warnings/errors:", [...consoleErrors]);
  assert.equal(consoleErrors.size, 0);
  if (integrationFlag === "--integration") {
    // Use only with a disposable gateway. The benchmark submits a bounded job.
    const choose = async name => {
      await switchEnvironment(["Analytics", "Benchmarks", "Market Replay"].includes(name) ? "Research Laboratory" : "Real Markets");
      await evaluate('(() => { const select = document.querySelector(".workspace-picker select"); select.value = ' +
        JSON.stringify(name) + '; select.dispatchEvent(new Event("change", { bubbles: true })); })()');
      await until('document.querySelector("h1")?.textContent === ' + JSON.stringify(name));
    };
    await choose("Instrument Workstation");
    await until('Array.from(document.querySelectorAll("dt")).some(dt => dt.textContent === "Price tick")');
    const selection = await evaluate('Array.from(document.querySelector(".instrument-picker select").options, o => o.value)');
    if (selection.length > 1) {
      const switchTo = async id => {
        await evaluate('(() => { const s = document.querySelector(".instrument-picker select"); s.value = ' +
          JSON.stringify(id) + '; s.dispatchEvent(new Event("change", {bubbles:true})); })()');
        await until('document.querySelector(".instrument-picker select")?.value === ' + JSON.stringify(id) + ' && document.querySelector(".chart-panel h2")?.textContent.includes(' + JSON.stringify(id) + ')');
        await until('Array.from(document.querySelectorAll("dt")).some(dt => dt.textContent === "Price tick")');
      };
      await switchTo(selection[1]);
      await switchTo(selection[0]);
    }
    console.log("Live instrument catalog loaded. Instrument choices:", selection.length);
    await choose("Analytics");
    await evaluate('document.querySelector(".metric-reference summary").click()');
    await until('document.querySelector(".reference-grid")?.getBoundingClientRect().height > 0');
    assert.equal(await evaluate('document.querySelectorAll(".reference-grid dt").length'), 18);
    assert.ok(await evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth"));
    await choose("Benchmarks");
    await evaluate(`(() => {
      const count = document.querySelector('input[type="number"]');
      Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value").set.call(count, "37");
      count.dispatchEvent(new Event("input", {bubbles:true}));
    })()`);
    await evaluate('document.querySelector(".benchmark-form").requestSubmit()');
    await until('document.querySelectorAll(".table-scroll tbody tr").length > 0');
    console.log("Live benchmark rows:", await evaluate('document.querySelectorAll(".table-scroll tbody tr").length'));

    // Use a longer chart fixture to exercise both range controls.
    await send("Fetch.enable", { patterns: [{ urlPattern: "*/bars?*" }] });
    const onRequest = async ({ data }) => {
      const { method, params } = JSON.parse(data);
      if (method !== "Fetch.requestPaused") return;
      const url = new URL(params.request.url);
      const interval = url.searchParams.get("interval");
      const step = interval === "1s" ? 1 : 60;
      const bars = Array.from({ length: 40 }, (_, i) => ({ open_time_ns: (1699999980 + step * i) * 1e9,
        open_micro: 100100000+i, low_micro: 100010000+i, high_micro: 100150000+i, close_micro: 100130000+i,
        quote_count: 4, finalized: i < 39 }));
      const history = { bars, interval, instrumentId: url.pathname.split("/").at(-2),
        basis: "QUOTE", priceUnit: "MICRO_INR", provider: "SYNTHETIC",
        history_truncated: false, limited: false, as_of_ns: String(bars.at(-1).open_time_ns) };
      await send("Fetch.fulfillRequest", { requestId: params.requestId, responseCode: 200,
        responseHeaders: [{ name: "Content-Type", value: "application/json" }], body: Buffer.from(JSON.stringify(history)).toString("base64") });
    };
    socket.addEventListener("message", onRequest);
    try {
      await choose("Charts");
      await until('document.querySelector(".chart-panel")?.textContent.includes("40 bars") && document.querySelector(".chart-canvas canvas")');
      await until('document.querySelectorAll(".chart-actions button").length === 2');
      await evaluate('Array.from(document.querySelectorAll(".chart-actions button")).find(b => b.textContent === "Last 30 bars").click()');
      await evaluate('Array.from(document.querySelectorAll(".chart-actions button")).find(b => b.textContent === "Fit history").click()');
      assert.ok(await evaluate('document.querySelector(".chart-wrap").clientHeight >= 320'));
      assert.ok(await evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth"), "Populated chart overflows the usable viewport");
      if (screenshotDirectory) {
        const { data } = await send("Page.captureScreenshot", { format: "png" });
        await writeFile(join(screenshotDirectory, "320-chart-fixture.png"), Buffer.from(data, "base64"));
      }
      await evaluate('document.querySelector(".chart-panel summary").click()');
      await until('document.querySelectorAll(".candle-history tbody tr").length === 40');
      console.log("Fixture chart rendered 40 bars, accepted both range controls and exposed all rows");
    } finally {
      socket.removeEventListener("message", onRequest);
      await send("Fetch.disable");
    }
    const watchResponse = await fetch(gateway + "/api/v1/market/watch");
    assert.ok(watchResponse.ok, "Failed to fetch market watch: HTTP " + watchResponse.status);
    const watch = await watchResponse.json();
    assert.ok(Array.isArray(watch?.instruments) && watch.instruments.length > 0);
    const longSymbol = "LONGIDENTIFIER".repeat(12);
    const stressWatch = { ...watch, instruments: watch.instruments.map((row, index) => index === 0
      ? { ...row, symbol: longSymbol, lastPrice: Number.MAX_SAFE_INTEGER } : row) };
    const stressQuote = async ({ data }) => {
      const { method, params } = JSON.parse(data);
      if (method === "Fetch.requestPaused") await send("Fetch.fulfillRequest", {
        requestId: params.requestId, responseCode: 200, responseHeaders: [{ name: "Content-Type", value: "application/json" }],
        body: Buffer.from(JSON.stringify(stressWatch)).toString("base64"),
      });
    };
    socket.addEventListener("message", stressQuote);
    await send("Fetch.enable", { patterns: [{ urlPattern: "*/api/v1/market/watch" }] });
    try {
      await choose("Overview");
      await until('document.querySelector(".quote-hero h2")?.textContent === ' + JSON.stringify(longSymbol));
      assert.equal(await evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth"), true, "Long quote identifier overflows viewport");
      assert.equal(await evaluate('Array.from(document.querySelectorAll(".quote-summary strong")).every(e => e.scrollWidth <= e.clientWidth)'), true, "Quote values clipped");
    } finally {
      socket.removeEventListener("message", stressQuote);
      await send("Fetch.disable");
    }
    console.log("Long symbol and large monetary quote fit at 320px");

    let offline = false;
    const simulateAvailability = async ({ data }) => {
      const { method, params } = JSON.parse(data);
      if (method !== "Fetch.requestPaused") return;
      const unavailable = offline || new URL(params.request.url).pathname === "/api/v1/health";
      if (unavailable) {
        await send("Fetch.fulfillRequest", { requestId: params.requestId, responseCode: offline ? 503 : 404,
          responseHeaders: [{ name: "Content-Type", value: "application/json" }],
          body: Buffer.from(JSON.stringify({ message: "Unavailable in browser test" })).toString("base64") });
      } else {
        await send("Fetch.continueRequest", { requestId: params.requestId });
      }
    };
    socket.addEventListener("message", simulateAvailability);
    await send("Fetch.enable", { patterns: [{ urlPattern: "*/api/*" }] });
    try {
      await until('document.querySelector(".degraded-banner")');
      await choose("Paper Trading");
      await until('Array.from(document.querySelectorAll("button")).some(b => b.textContent === "Seed demo book" && !b.disabled)');
      await choose("Market Replay");
      assert.equal(await evaluate('Array.from(document.querySelectorAll(".transport-controls button")).every(b => b.disabled)'), true);
      offline = true;
      await until('document.querySelector(".connection-banner[role=alert]")');
      await until('document.querySelector(".connection-banner")?.textContent.includes("last successful snapshot")');
      await choose("Paper Trading");
      assert.equal(await evaluate('document.querySelector(".order-ticket button[type=submit]").disabled'), true);
    } finally {
      socket.removeEventListener("message", simulateAvailability);
      await send("Fetch.disable");
    }
    await evaluate('document.querySelector(".icon-button").click()');
    await until('document.querySelector(".app-footer")?.textContent.includes("V1")');
    await until('Array.from(document.querySelectorAll("h2")).some(h => h.textContent === "Paper account")');
    assert.equal(await evaluate('Array.from(document.querySelectorAll("button")).some(b => b.textContent === "Seed demo book")'), false);
    console.log("Legacy replay gating, disconnected ticket and live v1 recovery passed");
  }
  await send("Page.navigate", { url: "about:blank" });
  await until('location.href === "about:blank"');
  await send("Page.navigate", { url: gateway });
  await until('document.querySelector(".world-refresh")');
  for (const [key, code] of [["Tab",9], ["Enter",13]]) {
    for (const type of ["keyDown","keyUp"]) await send("Input.dispatchKeyEvent", { type, key, windowsVirtualKeyCode: code });
    if (key === "Tab") assert.equal(await evaluate("document.activeElement.className"), "skip-link");
  }
  await until('document.activeElement.id === "main-content"');
  await send("Emulation.setEmulatedMedia", { features: [{ name: "prefers-reduced-motion", value: "reduce" }] });
  try {
    assert.equal(await evaluate('getComputedStyle(document.querySelector(".world-refresh")).transitionDuration'), "0s");
  } finally {
    await send("Emulation.setEmulatedMedia", { features: [] });
  }
  assert.deepEqual(exceptions, []);
  console.log("Keyboard skip link passed. No uncaught runtime exceptions.");
}
