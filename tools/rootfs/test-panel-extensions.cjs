const fs = require("fs");
const path = require("path");
const vm = require("vm");
const os = require("os");

const repo = process.argv[2] || path.resolve(__dirname, "../..");
const extRoot = path.join(repo, "rootfs/usr/share/denial-panel/extensions");
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "panel-test-"));
const configDir = path.join(tmp, "config");
fs.mkdirSync(configDir, { recursive: true });

function makePanel(ext, language) {
  const state = {};
  const panel = {
    extension: ext,
    extensionDir: path.join(extRoot, ext),
    language,
    paths: {
      home: tmp,
      data: path.join(tmp, "data"),
      config: configDir,
      state: path.join(tmp, "state"),
      cache: path.join(tmp, "cache"),
    },
    describe: null,
    actions: {},
    storage: {
      get: (k) => state[k],
      set: (k, v) => { state[k] = v; },
      delete: (k) => { delete state[k]; },
      keys: () => Object.keys(state).sort(),
    },
    log: (...args) => console.error("[log]", ...args),
    calls: [],
    readText: (rel) => fs.readFileSync(path.join(panel.extensionDir, rel), "utf8"),
    readFile: (p) => fs.readFileSync(p, "utf8"),
    writeFile: (p, text) => fs.writeFileSync(p, text, { mode: 0o600 }),
    getenv: (name) => process.env[name] ?? null,
    run: (program, args = []) => {
      const a = args.map(String);
      panel.calls.push({ program, args: a });
      if (program === "/usr/bin/busctl") {
        if (a.includes("GetStatus")) {
          if (a.includes("org.elish.ChargeControl")) {
            return {
              success: true, code: 0, stderr: "",
              stdout: JSON.stringify({
                type: "a{sv}",
                data: [{
                  Enabled: { type: "b", data: true },
                  Paused: { type: "b", data: false },
                  Limit: { type: "u", data: 80 },
                  KernelAvailable: { type: "b", data: true },
                  Held: { type: "b", data: false },
                  HoldReason: { type: "s", data: "" },
                  Bypass: { type: "b", data: false },
                  BypassIcl: { type: "u", data: 0 },
                  Capacity: { type: "i", data: 73 },
                  BatteryStatus: { type: "s", data: "Charging" },
                  ChargeFcc: { type: "t", data: 12400000 },
                  FvUv: { type: "t", data: 4450000 },
                  FvFfcUv: { type: "t", data: 4480000 },
                  StepEnable: { type: "b", data: true },
                  ThermalAuto: { type: "b", data: false },
                  ThermalLevel: { type: "u", data: 0 },
                  RechargeDelta: { type: "u", data: 5 },
                  EffFcc: { type: "t", data: 10800000 },
                  EffFv: { type: "t", data: 4450000 },
                  FccSource: { type: "s", data: "step" },
                  JeitaZone: { type: "i", data: 5 },
                  Error: { type: "s", data: "" },
                }],
              }),
            };
          }
          return {
            success: true, code: 0, stderr: "",
            stdout: JSON.stringify({
              type: "a{sv}",
              data: [{
                Slot: { type: "s", data: "_a" },
                Device: { type: "s", data: "/dev/block/by-name/boot_a" },
                Combined: { type: "b", data: true },
                RequestAvailable: { type: "b", data: true },
                RequestValid: { type: "b", data: true },
                RequestTarget: { type: "s", data: "uefi" },
                RequestGeneration: { type: "t", data: 12 },
                DefaultName: { type: "s", data: "Android" },
                TimeoutMs: { type: "u", data: 5000 },
                Error: { type: "s", data: "" },
              }],
            }),
          };
        }
        return { success: true, code: 0, stdout: "", stderr: "" };
      }
      if (program === "/usr/local/bin/elish-display-color") {
        if (a[0] === "status") {
          return {
            success: true, code: 0, stderr: "",
            stdout: [
              "panel: csot",
              "backend: denial",
              "saved_mode: vivid",
              "night_light: enabled=true temperature=4700",
              "cabc_mode: ui (/sys/foo/cabc_mode)",
              "hdr:",
              "  HDR: DSI-1 on",
              "",
            ].join("\n"),
          };
        }
        return { success: true, code: 0, stdout: "ok", stderr: "" };
      }
      if (program === "/usr/bin/wpctl") {
        if (a[0] === "status") {
          const byName = a.includes("-n") || a.includes("--name");
          return {
            success: true, code: 0, stderr: "",
            stdout: byName
              ? "alsa_output.platform-sound.HiFi__Speaker__sink\n"
              : "内置音频 Speaker playback\n",
          };
        }
        if (a[0] === "get-volume") {
          return { success: true, code: 0, stderr: "", stdout: "Volume: 0.50\n" };
        }
      }
      if (program === "/usr/bin/mkdir") {
        const dirs = a.filter((v) => !v.startsWith("-"));
        for (const dir of dirs) fs.mkdirSync(dir, { recursive: true });
        return { success: true, code: 0, stdout: "", stderr: "" };
      }
      if (program === "/usr/bin/rm") {
        for (const target of a.filter((v) => !v.startsWith("-"))) {
          try { fs.rmSync(target); } catch (e) {}
        }
        return { success: true, code: 0, stdout: "", stderr: "" };
      }
      if (program === "/usr/bin/systemctl") {
        return { success: true, code: 0, stdout: "", stderr: "" };
      }
      return { success: false, code: 127, stdout: "", stderr: `unexpected command ${program} ${a.join(" ")}` };
    },
  };
  return panel;
}

function loadExtension(ext, language) {
  const panel = makePanel(ext, language);
  const source = fs.readFileSync(path.join(extRoot, ext, "main.js"), "utf8");
  const context = vm.createContext({ panel, console, JSON, Math, Number, String, Boolean, RegExp, Array, Object });
  vm.runInContext(source, context, { filename: `${ext}/main.js` });
  return panel;
}

function validatePage(ext, pages) {
  if (!Array.isArray(pages) || pages.length === 0) throw new Error(`${ext}: no pages`);
  for (const page of pages) {
    if (!page.id || !page.title || !Array.isArray(page.sections) || page.sections.length === 0) {
      throw new Error(`${ext}: bad page ${JSON.stringify(page)}`);
    }
    for (const section of page.sections) {
      if (section.description !== undefined) {
        throw new Error(`${ext}: section has unsupported description`);
      }
      if (!Array.isArray(section.items) || section.items.length === 0) {
        throw new Error(`${ext}: empty section`);
      }
      for (const item of section.items) {
        if (!item.id || !item.type || !item.title) {
          throw new Error(`${ext}: bad item ${JSON.stringify(item)}`);
        }
        if (item.type === "choice") {
          if (!Array.isArray(item.options) || item.options.length < 2 || item.options.length > 6) {
            throw new Error(`${ext}: choice ${item.id} options count ${item.options && item.options.length}`);
          }
          if (typeof item.default !== "string" || !item.options.some((o) => o.value === item.default)) {
            throw new Error(`${ext}: choice ${item.id} invalid default ${item.default}`);
          }
        }
        if (item.type === "slider") {
          if (typeof item.min !== "number" || typeof item.max !== "number" ||
              typeof item.default !== "number" || !(item.step > 0)) {
            throw new Error(`${ext}: bad slider ${item.id}`);
          }
          if (item.default < item.min || item.default > item.max) {
            throw new Error(`${ext}: slider ${item.id} default out of range`);
          }
        }
        if (item.type === "toggle" && typeof item.default !== "boolean") {
          throw new Error(`${ext}: toggle ${item.id} default not bool`);
        }
        if (item.type === "curve") {
          if (!Array.isArray(item.points) || item.points.length < 1 || item.points.length > 32) {
            throw new Error(`${ext}: curve ${item.id} points invalid`);
          }
          const ids = new Set();
          for (const point of item.points) {
            if (!point.id || !point.label || typeof point.x !== "number" || !(point.x > 0)) {
              throw new Error(`${ext}: curve ${item.id} bad point ${JSON.stringify(point)}`);
            }
            if (ids.has(point.id)) throw new Error(`${ext}: curve ${item.id} duplicate point ${point.id}`);
            ids.add(point.id);
          }
          if (typeof item.min !== "number" || typeof item.max !== "number" ||
              typeof item.step !== "number" || !(item.step > 0)) {
            throw new Error(`${ext}: curve ${item.id} bad range`);
          }
          if (!Array.isArray(item.default) || item.default.length !== item.points.length) {
            throw new Error(`${ext}: curve ${item.id} default length mismatch`);
          }
          for (const value of item.default) {
            if (typeof value !== "number" || value < item.min || value > item.max) {
              throw new Error(`${ext}: curve ${item.id} default value out of range`);
            }
          }
        }
        if (item.type === "slider-list") {
          if (!Array.isArray(item.rows) || item.rows.length < 1 || item.rows.length > 32) {
            throw new Error(`${ext}: slider-list ${item.id} rows invalid`);
          }
          for (const row of item.rows) {
            if (!row.id || !row.title || typeof row.min !== "number" || typeof row.max !== "number" ||
                typeof row.default !== "number" || !(row.step > 0) ||
                row.default < row.min || row.default > row.max) {
              throw new Error(`${ext}: slider-list ${item.id} bad row ${JSON.stringify(row)}`);
            }
          }
        }
        if (item.type === "text") {
          if (item.maxLength !== undefined &&
              (!Number.isInteger(item.maxLength) || item.maxLength < 1 || item.maxLength > 256)) {
            throw new Error(`${ext}: text ${item.id} bad maxLength`);
          }
          if (item.default !== undefined && typeof item.default !== "string") {
            throw new Error(`${ext}: text ${item.id} default not string`);
          }
        }
        if (item.type === "info" && item.value === undefined) {
          throw new Error(`${ext}: info ${item.id} missing value`);
        }
        if (item.type === "action" && !item.handler) {
          throw new Error(`${ext}: action ${item.id} missing handler`);
        }
      }
    }
  }
}

const extensions = [
  "org.elish.charge-control",
  "org.elish.display-color",
  "org.elish.speaker-tuning",
  "org.elish.next-boot",
];

for (const ext of extensions) {
  for (const lang of ["en", "zh-Hans"]) {
    const panel = loadExtension(ext, lang);
    if (typeof panel.describe !== "function") throw new Error(`${ext}: no describe`);
    const result = panel.describe({});
    validatePage(ext, result.pages);
    console.log(`${ext} [${lang}]: ${result.pages[0].sections.length} sections, ` +
      result.pages[0].sections.reduce((n, s) => n + s.items.length, 0) + " items");
    if (lang === "zh-Hans") {
      const json = JSON.stringify(result);
      if (!json.includes("充电") && !json.includes("屏幕") && !json.includes("扬声器") && !json.includes("双系统")) {
        throw new Error(`${ext}: Chinese localization missing`);
      }
    }
  }
}

// Action smoke tests.
{
  const p = loadExtension("org.elish.charge-control", "en");
  const page = p.describe({}).pages[0];
  if (page.sections.length !== 3) {
    throw new Error("charge page should have 3 sections, got " + page.sections.length);
  }
  const items = page.sections.flatMap((section) => section.items);
  for (const [id, min, max, def] of [
    ["chargeFcc", 0.3, 12.4, 12.4],
    ["fvUv", 3.6, 4.79, 4.45],
    ["fvFfcUv", 3.6, 4.79, 4.48],
    ["thermalLevel", 0, 15, 0],
    ["rechargeDelta", 1, 100, 5],
  ]) {
    const item = items.find((candidate) => candidate.id === id);
    if (!item || item.type !== "slider" || item.min !== min || item.max !== max ||
        item.default !== def) {
      throw new Error("charge slider invalid: " + id + " " + JSON.stringify(item));
    }
  }
  for (const id of ["stepEnable", "thermalAuto"]) {
    const item = items.find((candidate) => candidate.id === id);
    if (!item || item.type !== "toggle") throw new Error("charge toggle missing: " + id);
  }
  if (!items.some((item) => item.id === "curve-state" && item.type === "info" &&
      item.value.includes("step") && item.value.includes("10.80 A"))) {
    throw new Error("charge curve state info missing");
  }
  const r = p.actions.apply({ enabled: true, paused: false, limit: "80" });
  if (!r.ok || r.values.limit !== "80") throw new Error("charge apply failed");
  p.calls.length = 0;
  const curve = p.actions.applyCurve({
    chargeFcc: 10, fvUv: 4.4, fvFfcUv: 4.48,
    stepEnable: true, thermalAuto: true, thermalLevel: 5, rechargeDelta: 10,
  });
  if (!curve.ok || curve.values.chargeFcc !== 10 || curve.values.fvUv !== 4.4 ||
      curve.values.thermalLevel !== 5 || curve.values.rechargeDelta !== 10) {
    throw new Error("charge applyCurve failed: " + JSON.stringify(curve));
  }
  const tuningCall = p.calls.find((call) => call.args.includes("ApplyTuning"));
  if (!tuningCall) throw new Error("charge applyCurve did not call ApplyTuning");
  const args = tuningCall.args;
  const sig = args.indexOf("a{sv}");
  if (sig < 0 || args[sig + 1] !== "7") {
    throw new Error("charge ApplyTuning signature/count invalid: " + args.join(" "));
  }
  const pairs = {};
  for (let i = sig + 2; i + 2 < args.length; i += 3) pairs[args[i]] = [args[i + 1], args[i + 2]];
  if (pairs.charge_fcc[1] !== "10000000" || pairs.fv_uv[1] !== "4400000" ||
      pairs.fv_ffc_uv[1] !== "4480000" || pairs.thermal_level[1] !== "5" ||
      pairs.thermal_auto[1] !== "1" || pairs.recharge_delta[1] !== "10") {
    throw new Error("charge ApplyTuning arguments invalid: " + JSON.stringify(pairs));
  }
  p.calls.length = 0;
  const reset = p.actions.resetCurve({});
  if (!reset.ok || reset.values.chargeFcc !== 12.4 || reset.values.fvUv !== 4.45) {
    throw new Error("charge resetCurve failed: " + JSON.stringify(reset));
  }
  if (!p.calls.some((call) => call.args.includes("ResetTuning"))) {
    throw new Error("charge resetCurve did not call ResetTuning");
  }
  const refreshed = p.actions.refresh({});
  if (!refreshed.ok || refreshed.values.chargeFcc !== 12.4 || refreshed.values.limit !== "80") {
    throw new Error("charge refresh failed: " + JSON.stringify(refreshed));
  }
}
{
  const p = loadExtension("org.elish.display-color", "en");
  for (const [handler, values] of [
    ["applyMode", { mode: "p3" }],
    ["applyHdr", { hdr: true }],
    ["applyEyecare", { eyecare: "custom", temp: 5000 }],
    ["applyCabc", { cabc: "still" }],
    ["applyPaper", { paper: "bw" }],
  ]) {
    const r = p.actions[handler](values);
    if (!r.ok) throw new Error(`display ${handler} failed`);
  }
  p.calls.length = 0;
  const reset = p.actions.reset({});
  if (!reset.ok) throw new Error("display reset failed");
  if (p.calls.length !== 1 || p.calls[0].args[0] !== "reset") {
    throw new Error("display reset should invoke the CLI reset command once");
  }
}
{
  const p = loadExtension("org.elish.speaker-tuning", "en");
  const first = p.describe({}).pages[0];
  if (first.sections.length !== 4) {
    throw new Error("speaker page should have 4 sections, got " + first.sections.length);
  }
  const speakerState = first.sections[0].items.find((item) => item.id === "speaker");
  if (!speakerState || !/Hardware speaker sink detected/.test(speakerState.value)) {
    throw new Error("speaker detection failed: " + JSON.stringify(speakerState));
  }
  if (!p.calls.some((call) => call.program === "/usr/bin/wpctl" &&
      call.args[0] === "status" && call.args.includes("-n"))) {
    throw new Error("speaker detection should query wpctl status -n");
  }
  const presetSection = first.sections[1];
  if (!presetSection.items.some((item) => item.id === "load-system")) {
    throw new Error("presets section should expose the system default preset above the equalizer");
  }
  if (presetSection.items.some((item) => item.id === "reset")) {
    throw new Error("presets section should not duplicate the system default action");
  }
  if (!first.sections[2].items.some((item) => item.id === "eqCurve")) {
    throw new Error("equalizer section should follow the presets section");
  }
  const items = first.sections.flatMap((section) => section.items);
  const curveItem = items.find((item) => item.id === "eqCurve");
  if (!curveItem || curveItem.type !== "curve" || curveItem.points.length !== 10 ||
      curveItem.default.length !== 10 || curveItem.min !== -12 || curveItem.max !== 6 ||
      curveItem.step !== 0.5 || curveItem.showRows !== true) {
    throw new Error("speaker curve item invalid: " + JSON.stringify(curveItem));
  }
  const nameItem = items.find((item) => item.id === "profileName");
  if (!nameItem || nameItem.type !== "text" || nameItem.maxLength !== 48) {
    throw new Error("speaker preset name item invalid: " + JSON.stringify(nameItem));
  }
  const profileItem = items.find((item) => item.id === "speakerProfile");
  if (!profileItem || profileItem.type !== "choice" || profileItem.options.length !== 6) {
    throw new Error("speaker compressor choice invalid: " + JSON.stringify(profileItem));
  }
  const customItems = p.describe({ speakerProfile: "custom" }).pages[0].sections.flatMap((s) => s.items);
  for (const id of ["threshold", "ratio", "attack", "release", "knee", "limiterRelease"]) {
    if (!customItems.some((item) => item.id === id && item.type === "slider")) {
      throw new Error("speaker custom slider missing: " + id);
    }
  }
  if (customItems.some((item) => item.id === "makeup" || item.id === "ceiling")) {
    throw new Error("speaker custom mode must not expose makeup/ceiling sliders");
  }

  // The system preset removes the user fragment and resets both the curve
  // and the compressor choice.
  p.calls.length = 0;
  const system = p.actions.loadBuiltin({}, { item: "load-system" });
  if (!system.ok || system.values.eqEnabled !== true ||
      system.values.eqCurve.some((value) => value !== 0) ||
      system.values.speakerProfile !== "standard") {
    throw new Error("speaker system preset load failed: " + JSON.stringify(system));
  }
  if (!p.calls.some((call) => call.program === "/usr/bin/systemctl" &&
      call.args.join(" ") === "--user restart wireplumber")) {
    throw new Error("speaker system preset did not restart user wireplumber");
  }

  // Builtin preset load returns a curve that fits the curve item.
  const warm = p.actions.loadBuiltin({}, { item: "load-warm" });
  if (!warm.ok || warm.values.eqEnabled !== true || warm.values.eqCurve.length !== 10 ||
      warm.values.eqCurve[0] !== -2 || warm.values.eqCurve[1] !== -1.5) {
    throw new Error("speaker builtin preset load failed: " + JSON.stringify(warm));
  }

  // Apply with EQ on: two graphs, compressor first (index 0) and EQ second
  // (index 1) so PipeWire runs EQ before the limiter.
  const bass = [3, 2.5, 1.5, 0.5, 0, 0, 0, 0, -0.5, -1];
  p.calls.length = 0;
  const applied = p.actions.apply({ eqCurve: bass, eqEnabled: true, speakerProfile: "movie" });
  if (!applied.ok || applied.values.speakerProfile !== "movie" ||
      applied.values.eqCurve[0] !== 3) {
    throw new Error("speaker apply failed: " + JSON.stringify(applied));
  }
  if (!p.calls.some((call) => call.program === "/usr/bin/systemctl" &&
      call.args.join(" ") === "--user restart wireplumber")) {
    throw new Error("speaker apply did not restart user wireplumber");
  }
  const confPath = path.join(configDir, "wireplumber/wireplumber.conf.d/99-elish-speaker-profile.conf");
  const conf = fs.readFileSync(confPath, "utf8");
  const graphLines = conf.split("\n").map((line) => line.trim())
    .filter((line) => line.startsWith("{ nodes = ["));
  if (graphLines.length !== 2) {
    throw new Error("speaker apply should write two filter graphs, got " + graphLines.length + ":\n" + conf);
  }
  if (!graphLines[0].includes("elish_speaker_compressor")) {
    throw new Error("speaker graph 0 must be the compressor (runs last):\n" + graphLines[0]);
  }
  if (!graphLines[1].includes("elish_speaker_eq") || !graphLines[1].includes('"g" = -9.0')) {
    throw new Error("speaker graph 1 must be the equalizer with -9.0 preamp:\n" + graphLines[1]);
  }
  for (const graph of graphLines) {
    if (graph.length > 511) {
      throw new Error("speaker graph exceeds 511 bytes (" + graph.length + "): " + graph);
    }
  }
  if (!graphLines[0].includes('"Makeup (dB)" = 0.0') ||
      !graphLines[0].includes('"Ceiling (dB)" = -2.0') ||
      !graphLines[0].includes('"Threshold (dB)" = -18.0')) {
    throw new Error("speaker movie compressor values invalid:\n" + graphLines[0]);
  }
  if (!conf.includes("override.node.filter-graph.rules")) {
    throw new Error("speaker profile must override node.filter-graph.rules");
  }

  // EQ off and flat curves only write the compressor graph.
  const eqOff = p.actions.apply({ eqCurve: bass, eqEnabled: false, speakerProfile: "standard" });
  if (!eqOff.ok) throw new Error("speaker apply eq-off failed");
  const offGraphs = fs.readFileSync(confPath, "utf8").split("\n")
    .map((line) => line.trim()).filter((line) => line.startsWith("{ nodes = ["));
  if (offGraphs.length !== 1 || !offGraphs[0].includes("elish_speaker_compressor") ||
      offGraphs[0].includes("elish_speaker_eq")) {
    throw new Error("speaker EQ off should write only the compressor graph:\n" + fs.readFileSync(confPath, "utf8"));
  }
  const flat = p.actions.apply({ eqCurve: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0], eqEnabled: true });
  if (!flat.ok) throw new Error("speaker apply flat failed");
  const flatGraphs = fs.readFileSync(confPath, "utf8").split("\n")
    .map((line) => line.trim()).filter((line) => line.startsWith("{ nodes = ["));
  if (flatGraphs.length !== 1 || flatGraphs[0].includes("elish_speaker_eq")) {
    throw new Error("speaker flat curve should write only the compressor graph");
  }

  // Custom compressor values are clamped to the safety limits.
  const custom = p.actions.apply({
    speakerProfile: "custom", threshold: -25, ratio: 3, attack: 4, release: 100,
    knee: 5, makeup: 5, ceiling: 0, limiterRelease: 100,
  });
  if (!custom.ok) throw new Error("speaker custom apply failed");
  const customConf = fs.readFileSync(confPath, "utf8");
  if (!customConf.includes('"Makeup (dB)" = 0.0') ||
      !customConf.includes('"Ceiling (dB)" = -2.0') ||
      !customConf.includes('"Threshold (dB)" = -25.0')) {
    throw new Error("speaker custom safety clamps invalid:\n" + customConf);
  }

  // Save / load presets (no arbitrary count limit).
  const curve = [1, 0, 0, 0, 0, 0, 0, 0, 0, 0];
  const saved = p.actions.saveEq({ profileName: "  My curve  ", eqCurve: curve });
  if (!saved.ok || saved.values.profileName !== "" || saved.values.eqCurve[0] !== 1) {
    throw new Error("speaker saveEq failed: " + JSON.stringify(saved));
  }
  const savedItems = p.describe({}).pages[0].sections.flatMap((s) => s.items);
  if (!savedItems.some((item) => item.id === "saved0" && item.type === "action")) {
    throw new Error("saved preset load action missing");
  }
  const loaded = p.actions.loadSaved({}, { item: "saved0" });
  if (!loaded.ok || loaded.values.eqCurve[0] !== 1 || loaded.values.eqEnabled !== true) {
    throw new Error("speaker loadSaved failed: " + JSON.stringify(loaded));
  }
  let emptyNameError = false;
  try {
    p.actions.saveEq({ profileName: "   ", eqCurve: curve });
  } catch (error) {
    emptyNameError = true;
  }
  if (!emptyNameError) throw new Error("speaker saveEq accepted an empty name");
  for (const name of ["A", "B", "C", "D", "E", "F"]) {
    const r = p.actions.saveEq({ profileName: name, eqCurve: curve });
    if (!r.ok) throw new Error("speaker saveEq " + name + " failed");
  }
  const stored = p.storage.get("eqPresets");
  if (JSON.stringify(Object.keys(stored)) !== JSON.stringify(["My curve", "A", "B", "C", "D", "E", "F"])) {
    throw new Error("speaker saved presets lost entries: " + JSON.stringify(Object.keys(stored)));
  }
  if (!p.describe({}).pages[0].sections.flatMap((s) => s.items)
      .some((item) => item.id === "saved6" && item.type === "action")) {
    throw new Error("speaker saved preset list truncated");
  }

  // The system default preset removes the user fragment and restores defaults.
  const reset = p.actions.loadBuiltin({}, { item: "load-system" });
  if (!reset.ok || reset.values.speakerProfile !== "standard" ||
      reset.values.eqEnabled !== true || reset.values.eqCurve[0] !== 0) {
    throw new Error("speaker system default restore failed: " + JSON.stringify(reset));
  }
  if (fs.existsSync(confPath)) throw new Error("speaker system default left the user fragment behind");
}
{
  const p = loadExtension("org.elish.next-boot", "en");
  const r = p.actions.write({ target: "uefi", reboot: false });
  if (!r.ok || r.values.target !== "uefi") throw new Error("next-boot write failed");
}

console.log("all panel extension tests passed");
