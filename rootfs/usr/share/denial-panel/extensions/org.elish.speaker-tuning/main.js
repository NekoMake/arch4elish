// Denial Panel extension: 10-band speaker equalizer, saved EQ curves and
// dynamic-compression presets.
//
// The real speaker sink is processed by our LADSPA plugins through
// WirePlumber's node.filter-graph.rules: the 10-band equalizer runs first and
// the compressor/limiter runs after it.  WirePlumber merges fragments from
// $XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d with highest priority and
// supports `override.<section>` to replace a section completely.  Therefore
// this extension can apply a profile entirely as the logged-in user: write a
// user fragment with `override.node.filter-graph.rules` and restart the user
// WirePlumber service.  No root or system config is touched.
const api = globalThis.panel;

const WP_DIR = "wireplumber/wireplumber.conf.d";
const WP_FILE = "99-elish-speaker-profile.conf";
const SINK = "alsa_output.platform-sound.HiFi__Speaker__sink";

const EQ_CURVE_ID = "eqCurve";
const EQ_ENABLED_ID = "eqEnabled";
const COMPRESSOR_PRESET_ID = "speakerProfile";
const PROFILE_NAME_ID = "profileName";
const SAVED_PRESETS_KEY = "eqPresets";
const APPLIED_EQ_KEY = "appliedEq";

const FREQUENCIES = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];
const BAND_IDS = ["b31", "b62", "b125", "b250", "b500", "b1k", "b2k", "b4k", "b8k", "b16k"];
const BAND_LABELS = [
  "31 Hz",
  "62 Hz",
  "125 Hz",
  "250 Hz",
  "500 Hz",
  "1 kHz",
  "2 kHz",
  "4 kHz",
  "8 kHz",
  "16 kHz",
];
const EQ_MIN = -12;
const EQ_MAX = 6;
const EQ_STEP = 0.5;
const DEFAULT_EQ = FREQUENCIES.map(() => 0);
const BUILTIN_EQ = {
  system: DEFAULT_EQ,
  flat: DEFAULT_EQ,
  warm: [-2, -1.5, -0.5, 0, 1, 1.5, 1, 0.5, -0.5, -1],
  vocal: [-3, -2, -1, 0, 1, 2, 2, 1.5, 0.5, -1],
  bass: [3, 2.5, 1.5, 0.5, 0, 0, 0, 0, -0.5, -1],
  clarity: [-1, -0.5, 0, 0.5, 1, 1.5, 2, 2.5, 2, 1],
};
const BUILTIN_LABELS = {
  system: ["System default", "系统默认"],
  flat: ["Flat", "平坦"],
  warm: ["Warm", "温暖"],
  vocal: ["Vocal", "人声"],
  bass: ["Bass boost", "低音增强"],
  clarity: ["Clarity", "清晰"],
};

// Keep makeup at 0 dB and ceiling at or below -2 dB in every preset: the
// speaker path is only validated up to Digital PCM Volume 800 (-2.25 dB) and
// the limiter ceiling must not be raised.  Presets only shape dynamics.
const COMPRESSOR_PRESETS = {
  standard: {
    threshold: -15.0,
    ratio: 4.0,
    attack: 5.0,
    release: 150.0,
    knee: 6.0,
    makeup: 0.0,
    ceiling: -2.0,
    limiterRelease: 120.0,
  },
  music: {
    threshold: -12.0,
    ratio: 2.5,
    attack: 15.0,
    release: 220.0,
    knee: 8.0,
    makeup: 0.0,
    ceiling: -2.0,
    limiterRelease: 150.0,
  },
  movie: {
    threshold: -18.0,
    ratio: 5.0,
    attack: 8.0,
    release: 260.0,
    knee: 6.0,
    makeup: 0.0,
    ceiling: -2.0,
    limiterRelease: 150.0,
  },
  voice: {
    threshold: -20.0,
    ratio: 7.0,
    attack: 3.0,
    release: 120.0,
    knee: 4.0,
    makeup: 0.0,
    ceiling: -2.0,
    limiterRelease: 100.0,
  },
  night: {
    threshold: -22.0,
    ratio: 9.0,
    attack: 2.0,
    release: 90.0,
    knee: 4.0,
    makeup: 0.0,
    ceiling: -2.0,
    limiterRelease: 90.0,
  },
};

const PARAM_KEYS = [
  "threshold",
  "ratio",
  "attack",
  "release",
  "knee",
  "makeup",
  "ceiling",
  "limiterRelease",
];
const PARAM_LIMITS = {
  threshold: [-60, 0],
  ratio: [1, 20],
  attack: [0.1, 100],
  release: [10, 1000],
  knee: [0, 24],
  makeup: [-24, 0],
  ceiling: [-24, -2],
  limiterRelease: [10, 500],
};

function zh() {
  return String(api.language).toLowerCase().startsWith("zh");
}
function tr(en, cn) {
  return zh() ? cn : en;
}
function text(en, cn) {
  return { en: en, "zh-Hans": cn };
}

function profilePath() {
  return String(api.paths.config).replace(/\/+$/, "") + "/" + WP_DIR + "/" + WP_FILE;
}

function wpDirPath() {
  return String(api.paths.config).replace(/\/+$/, "") + "/" + WP_DIR;
}

function clamp(value, low, high, fallback) {
  const n = Number(value);
  if (!Number.isFinite(n)) {
    return fallback;
  }
  return Math.min(high, Math.max(low, n));
}

function snapEq(value, fallback) {
  const n = Number(value);
  if (!Number.isFinite(n)) {
    return fallback;
  }
  const snapped = Math.round((n - EQ_MIN) / EQ_STEP) * EQ_STEP + EQ_MIN;
  return clamp(Number(snapped.toFixed(1)), EQ_MIN, EQ_MAX, fallback);
}

function normalizeCurve(raw) {
  if (!Array.isArray(raw) || raw.length !== FREQUENCIES.length) {
    return DEFAULT_EQ.slice();
  }
  return raw.map((value, index) => snapEq(value, DEFAULT_EQ[index]));
}

function isFlat(curve) {
  return curve.every((value) => Math.abs(value) < 0.001);
}

function preampFor(curve) {
  let peak = 0;
  for (const value of curve) {
    if (value > peak) {
      peak = value;
    }
  }
  // 6 dB headroom below unity plus a cut matching the largest boost.  This
  // keeps every band's peak below the -2 dB limiter ceiling even with
  // makeup gain fixed at 0 dB.
  return Number((-6.0 - peak).toFixed(1));
}

function savedPresets() {
  const raw = api.storage.get(SAVED_PRESETS_KEY);
  if (!raw || typeof raw !== "object" || Array.isArray(raw)) {
    return {};
  }
  const clean = {};
  for (const name of Object.keys(raw)) {
    if (name.length === 0 || name.length > 48) {
      continue;
    }
    clean[name] = normalizeCurve(raw[name]);
  }
  return clean;
}

function savedNames() {
  return Object.keys(savedPresets());
}

function currentCurve(values) {
  if (values && Array.isArray(values[EQ_CURVE_ID])) {
    return normalizeCurve(values[EQ_CURVE_ID]);
  }
  const stored = api.storage.get(APPLIED_EQ_KEY);
  if (Array.isArray(stored)) {
    return normalizeCurve(stored);
  }
  return DEFAULT_EQ.slice();
}

function eqEnabled(values) {
  return !values || values[EQ_ENABLED_ID] !== false;
}

function normalizeParams(raw, fallback) {
  const base = fallback || COMPRESSOR_PRESETS.standard;
  const result = {};
  for (const key of PARAM_KEYS) {
    result[key] = clamp(raw[key], PARAM_LIMITS[key][0], PARAM_LIMITS[key][1], base[key]);
  }
  return result;
}

function compressorPresetFrom(values) {
  const requested = typeof values[COMPRESSOR_PRESET_ID] === "string"
    ? values[COMPRESSOR_PRESET_ID]
    : "standard";
  return requested === "custom" || COMPRESSOR_PRESETS[requested] ? requested : "standard";
}

function compressorFromValues(values, preset) {
  if (preset === "custom") {
    return normalizeParams({
      threshold: values.threshold,
      ratio: values.ratio,
      attack: values.attack,
      release: values.release,
      knee: values.knee,
      makeup: values.makeup,
      ceiling: values.ceiling,
      limiterRelease: values.limiterRelease,
    }, COMPRESSOR_PRESETS.standard);
  }
  return COMPRESSOR_PRESETS[preset] || COMPRESSOR_PRESETS.standard;
}

function number(value, digits) {
  return Number(value).toFixed(digits === undefined ? 1 : digits);
}

function renderConfig(curve, compressor, enabled) {
  // Keep filter node objects compact: spa.alsa copies string properties into
  // a 511-byte buffer and rejects longer values.  The equalizer node uses
  // short port names (b31..b16k) and an automatic preamp.
  const flat = isFlat(curve);
  const compressorNode = '{ type = ladspa name = elish_speaker_compressor plugin = elish-speaker-compressor label = elish_speaker_compressor control = { "Threshold (dB)" = ' +
    number(compressor.threshold) +
    ' "Ratio" = ' +
    number(compressor.ratio) +
    ' "Attack (ms)" = ' +
    number(compressor.attack) +
    ' "Release (ms)" = ' +
    number(compressor.release) +
    ' "Knee (dB)" = ' +
    number(compressor.knee) +
    ' "Makeup (dB)" = ' +
    number(compressor.makeup) +
    ' "Ceiling (dB)" = ' +
    number(compressor.ceiling) +
    ' "Limiter Release (ms)" = ' +
    number(compressor.limiterRelease) +
    ' "Sample Rate" = 48000.0 } }';
  const compressorGraph = '{ nodes = [ ' + compressorNode + ' ] }';
  const graphs = [];
  if (enabled && !flat) {
    const controls = curve
      .map((value, index) => '"' + BAND_IDS[index] + '" = ' + number(value))
      .join(" ");
    const eqNode = '{ type = ladspa name = elish_speaker_eq plugin = elish-speaker-eq label = elish_speaker_eq control = { "g" = ' +
      number(preampFor(curve)) +
      " " +
      controls +
      " } }";
    const eqGraph = '{ nodes = [ ' + eqNode + ' ] }';
    // PipeWire's audioconvert processes filter graphs in descending index
    // order (verified on 1.6.12): the higher index runs first.  Keep the
    // compressor as index 0 so the limiter always runs after the equalizer.
    graphs.push(compressorGraph, eqGraph);
  } else {
    graphs.push(compressorGraph);
  }
  for (const graph of graphs) {
    if (graph.length > 511) {
      throw new Error(
        tr(
          "Generated filter graph exceeds the 511-byte ALSA property limit (" + graph.length + " bytes)",
          "生成的滤镜图超过 ALSA 属性 511 字节上限（" + graph.length + " 字节）"
        )
      );
    }
  }
  return [
    "# Generated by org.elish.speaker-tuning (Denial Panel extension).",
    "# This user-level fragment overrides the system compressor rule.",
    "override.node.filter-graph.rules = [",
    "  {",
    "    matches = [",
    '      { media.class = "Audio/Sink" node.name = "' + SINK + '" }',
    "    ]",
    "    actions = {",
    "      create-filter-graph = [",
    graphs.map((graph) => "        " + graph).join("\n"),
    "      ]",
    "    }",
    "  }",
    "]",
    "",
  ].join("\n");
}

function ensureDir() {
  const result = api.run("/usr/bin/mkdir", ["-p", "-m", "0755", wpDirPath()]);
  if (!result.success) {
    throw new Error((result.stderr || result.stdout || "mkdir failed").trim());
  }
}

function restartWirePlumber() {
  const result = api.run("/usr/bin/systemctl", ["--user", "restart", "wireplumber"], {
    timeoutMs: 10000,
  });
  if (!result.success) {
    throw new Error((result.stderr || result.stdout || "wireplumber restart failed").trim());
  }
}

function speakerSinkPresent() {
  // `wpctl status` prints human descriptions by default; -n/--name is needed
  // to see the PipeWire node.name that matches SINK.
  const result = api.run("/usr/bin/wpctl", ["status", "-n"], { timeoutMs: 4000 });
  if (!result.success) {
    return false;
  }
  return result.stdout.indexOf(SINK) >= 0 || result.stdout.indexOf("HiFi__Speaker__sink") >= 0;
}

function currentSinkVolume() {
  const result = api.run("/usr/bin/wpctl", ["get-volume", "@DEFAULT_AUDIO_SINK@"], {
    timeoutMs: 4000,
  });
  if (!result.success) {
    return null;
  }
  const match = /Volume:\s*([0-9.]+)/.exec(result.stdout);
  return match ? Number(match[1]) : null;
}

function profileExists() {
  try {
    return api.readFile(profilePath()).length > 0;
  } catch (error) {
    return false;
  }
}

function presetLoadActions() {
  const items = [];
  for (const key of Object.keys(BUILTIN_EQ)) {
    items.push({
      id: "load-" + key,
      type: "action",
      title: text("Load " + BUILTIN_LABELS[key][0], "载入" + BUILTIN_LABELS[key][1]),
      handler: "loadBuiltin",
    });
  }
  const names = savedNames();
  for (let index = 0; index < names.length; index += 1) {
    items.push({
      id: "saved" + index,
      type: "action",
      title: text("Load: " + names[index], "载入：" + names[index]),
      handler: "loadSaved",
    });
  }
  return items;
}

api.describe = (values) => {
  const curve = currentCurve(values);
  const enabled = eqEnabled(values);
  const compressorPreset = compressorPresetFrom(values);
  const compressor = compressorFromValues(values, compressorPreset);
  const sinkPresent = speakerSinkPresent();
  const volume = currentSinkVolume();
  const hasProfile = profileExists();
  const savedCount = savedNames().length;
  const custom = compressorPreset === "custom";

  const stateItems = [
    {
      id: "speaker",
      type: "info",
      title: text("Speaker path", "扬声器链路"),
      description: text(
        "Equalizer and compressor/limiter run inside WirePlumber on the real hardware sink.",
        "均衡器与压缩/限幅器在 WirePlumber 中作用于真实硬件 sink。"
      ),
      value: sinkPresent
        ? tr("Hardware speaker sink detected", "已检测到硬件扬声器 sink")
        : tr("Hardware speaker sink not detected", "未检测到硬件扬声器 sink"),
    },
    {
      id: "volume",
      type: "info",
      title: text("Current output volume", "当前输出音量"),
      value: volume === null ? tr("unavailable", "不可用") : Math.round(volume * 100) + "%",
    },
    {
      id: "profile-state",
      type: "info",
      title: text("User profile override", "用户配置覆盖"),
      value: hasProfile
        ? tr("Active (user WirePlumber fragment)", "已启用（用户级 WirePlumber 片段）")
        : tr("Default (system configuration)", "默认（系统配置）"),
    },
  ];

  const eqItems = [
    {
      id: EQ_ENABLED_ID,
      type: "toggle",
      title: text("Enable equalizer", "启用均衡器"),
      description: text(
        "When off, Apply writes only the compressor/limiter; the curve is kept for later.",
        "关闭时应用只写入压缩/限幅器；曲线仍会保留。"
      ),
      default: true,
    },
    {
      id: EQ_CURVE_ID,
      type: "curve",
      title: text("10-band equalizer", "10 段均衡器"),
      description: text(
        "Drag the curve or the rows below. Range -12 to +6 dB; preamp automatically drops by the largest boost plus 6 dB.",
        "拖动曲线或下方滑条。范围 -12 到 +6 dB；前级会按最大提升自动再衰减 6 dB。"
      ),
      min: EQ_MIN,
      max: EQ_MAX,
      step: EQ_STEP,
      unit: "dB",
      showRows: true,
      points: FREQUENCIES.map((x, index) => ({
        id: BAND_IDS[index],
        label: BAND_LABELS[index],
        x,
      })),
      default: curve,
    },
    {
      id: PROFILE_NAME_ID,
      type: "text",
      title: text("Preset name", "预设名称"),
      description: text(
        "Name the current curve and save it; saved presets appear as Load buttons in the presets section.",
        "为当前曲线命名并保存；保存后会出现在预设区的载入按钮中。"
      ),
      placeholder: text("My speaker curve", "我的扬声器曲线"),
      maxLength: 48,
      default: "",
    },
    {
      id: "saveEq",
      type: "action",
      title: text("Save EQ preset", "保存均衡预设"),
      description: text(
        "Stores the current curve in panel.storage under the given name.",
        "按名称将当前曲线保存到 panel.storage。"
      ),
      handler: "saveEq",
    },
    {
      id: "savedState",
      type: "info",
      title: text("Saved presets", "已保存预设"),
      value: tr(
        savedCount + " saved",
        "已保存 " + savedCount + " 个"
      ),
    },
  ];

  const eqPresetItems = presetLoadActions().concat([
    {
      id: "apply",
      type: "action",
      title: text("Apply EQ and compressor", "应用均衡器与压缩器"),
      description: text(
        "Writes the user WirePlumber fragment and restarts user WirePlumber.",
        "写入用户级 WirePlumber 片段并重启用户 WirePlumber。"
      ),
      handler: "apply",
    },
  ]);

  const compressorItems = [
    {
      id: COMPRESSOR_PRESET_ID,
      type: "choice",
      title: text("Compressor preset", "压缩器预设"),
      description: text(
        "Shapes dynamic compression only; limiter ceiling stays at -2 dB and makeup gain stays 0 dB.",
        "仅调整动态压缩；限幅上限保持 -2 dB，补偿增益保持 0 dB。"
      ),
      default: compressorPreset,
      options: [
        { value: "standard", label: text("Standard (balanced)", "标准（均衡）") },
        { value: "music", label: text("Music (lighter compression)", "音乐（轻压缩）") },
        { value: "movie", label: text("Movie (dialogue and effects)", "电影（对白与音效）") },
        { value: "voice", label: text("Voice (clear speech)", "人声（清晰语音）") },
        { value: "night", label: text("Night (quiet listening)", "夜间（低音量）") },
        { value: "custom", label: text("Custom", "自定义") },
      ],
    },
  ];

  if (custom) {
    compressorItems.push(
      {
        id: "threshold",
        type: "slider",
        title: text("Threshold (dB)", "阈值 (dB)"),
        min: -60,
        max: 0,
        step: 1,
        default: compressor.threshold,
      },
      {
        id: "ratio",
        type: "slider",
        title: text("Ratio", "压缩比"),
        min: 1,
        max: 20,
        step: 0.5,
        default: compressor.ratio,
      },
      {
        id: "attack",
        type: "slider",
        title: text("Attack (ms)", "启动时间 (ms)"),
        min: 0.1,
        max: 100,
        step: 0.5,
        default: compressor.attack,
      },
      {
        id: "release",
        type: "slider",
        title: text("Release (ms)", "释放时间 (ms)"),
        min: 10,
        max: 1000,
        step: 10,
        default: compressor.release,
      },
      {
        id: "knee",
        type: "slider",
        title: text("Knee (dB)", "拐点 (dB)"),
        min: 0,
        max: 24,
        step: 1,
        default: compressor.knee,
      },
      {
        id: "limiterRelease",
        type: "slider",
        title: text("Limiter release (ms)", "限幅释放时间 (ms)"),
        min: 10,
        max: 500,
        step: 10,
        default: compressor.limiterRelease,
      }
    );
  }

  return {
    pages: [
      {
        id: "main",
        title: text("Speaker Sound", "扬声器音质"),
        description: text(
          "10-band equalizer, saved curves and compressor presets for the elish LADSPA speaker chain. Keep the default safety limits when raising volume.",
          "elish LADSPA 扬声器链路的 10 段均衡器、保存曲线与压缩器预设。提高音量时请保留默认安全上限。"
        ),
        sections: [
          { title: text("Current state", "当前状态"), items: stateItems },
          { title: text("Presets and apply", "预设与应用"), items: eqPresetItems },
          { title: text("Equalizer", "均衡器"), items: eqItems },
          { title: text("Compressor", "压缩器"), items: compressorItems },
        ],
      },
    ],
  };
};

function restoreSystemDefault() {
  const path = profilePath();
  try {
    api.readFile(path);
    const result = api.run("/usr/bin/rm", ["-f", path]);
    if (!result.success) {
      throw new Error((result.stderr || result.stdout || "rm failed").trim());
    }
  } catch (error) {
    if (!/no such file|ENOENT|cannot read/i.test(String(error && error.message ? error.message : error))) {
      throw error;
    }
  }
  restartWirePlumber();
  api.storage.delete(APPLIED_EQ_KEY);
  return {
    ok: true,
    message: tr(
      "Removed user speaker profile; system default restored",
      "已移除用户扬声器配置，恢复系统默认"
    ),
    values: {
      [EQ_CURVE_ID]: DEFAULT_EQ,
      [EQ_ENABLED_ID]: true,
      [COMPRESSOR_PRESET_ID]: "standard",
    },
  };
}

function builtinHandler(key) {
  return (values, context) => {
    if (key === "system") {
      return restoreSystemDefault();
    }
    const curve = BUILTIN_EQ[key] || DEFAULT_EQ;
    return {
      ok: true,
      message: tr("Loaded EQ preset: " + BUILTIN_LABELS[key][0], "已载入均衡预设：" + BUILTIN_LABELS[key][1]),
      values: { [EQ_CURVE_ID]: curve, [EQ_ENABLED_ID]: true },
    };
  };
}

api.actions.loadBuiltin = (values, context) => {
  // The action item id is "load-<key>"; context.item tells us which one.
  const item = context && typeof context.item === "string" ? context.item : "";
  const key = item.startsWith("load-") ? item.slice(5) : "flat";
  return builtinHandler(key)(values, context);
};

api.actions.loadSaved = (values, context) => {
  const item = context && typeof context.item === "string" ? context.item : "";
  const index = item.startsWith("saved") ? Number(item.slice(5)) : NaN;
  const names = savedNames();
  if (!Number.isInteger(index) || index < 0 || index >= names.length) {
    throw new Error(tr("Saved preset not found", "未找到已保存预设"));
  }
  const name = names[index];
  return {
    ok: true,
    message: tr("Loaded EQ preset: " + name, "已载入均衡预设：" + name),
    values: { [EQ_CURVE_ID]: savedPresets()[name], [EQ_ENABLED_ID]: true },
  };
};

api.actions.saveEq = (values) => {
  const name = String(values[PROFILE_NAME_ID] ?? "").trim().slice(0, 48);
  if (!name) {
    throw new Error(tr("Enter a preset name first", "请先输入预设名称"));
  }
  const saved = savedPresets();
  const curve = currentCurve(values);
  saved[name] = curve;
  api.storage.set(SAVED_PRESETS_KEY, saved);
  return {
    ok: true,
    message: tr("Saved EQ preset: " + name, "已保存均衡预设：" + name),
    values: { [PROFILE_NAME_ID]: "", [EQ_CURVE_ID]: curve },
  };
};

api.actions.apply = (values) => {
  const curve = currentCurve(values);
  const enabled = eqEnabled(values);
  const compressorPreset = compressorPresetFrom(values);
  const compressor = compressorFromValues(values, compressorPreset);
  ensureDir();
  api.writeFile(profilePath(), renderConfig(curve, compressor, enabled));
  restartWirePlumber();
  api.storage.set(APPLIED_EQ_KEY, curve);
  return {
    ok: true,
    message: tr(
      "Applied speaker profile" + (enabled ? " (EQ on)" : " (EQ off)"),
      "已应用扬声器配置" + (enabled ? "（EQ 开启）" : "（EQ 关闭）")
    ),
    values: { [EQ_CURVE_ID]: curve, [COMPRESSOR_PRESET_ID]: compressorPreset },
  };
};

