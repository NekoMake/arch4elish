// Denial Panel extension: charging control.
//
// The panel script runs as the desktop user; the privileged part lives in the
// existing org.elish.ChargeControl system D-Bus service.  We talk to it with
// busctl and JSON output so the script stays synchronous and dependency-free.
const api = globalThis.panel;

const BUS_NAME = "org.elish.ChargeControl";
const OBJECT_PATH = "/org/elish/ChargeControl";
const INTERFACE = "org.elish.ChargeControl1";
const BUSCTL = "/usr/bin/busctl";
const LIMITS = [50, 80, 90];
const TUNING_DEFAULTS = {
  charge_fcc: 12400000,
  fv_uv: 4450000,
  fv_ffc_uv: 4480000,
  step_enable: 1,
  thermal_auto: 0,
  thermal_level: 0,
  recharge_delta: 5,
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

function run(args, timeoutMs) {
  return api.run(BUSCTL, ["--json=short"].concat(args), { timeoutMs: timeoutMs || 4000 });
}

function parseStatus(stdout) {
  let parsed;
  try {
    parsed = JSON.parse(stdout);
  } catch (error) {
    throw new Error(tr("invalid D-Bus response: ", "无效的 D-Bus 响应：") + error.message);
  }
  const data = parsed && parsed.data && parsed.data[0];
  if (!data || typeof data !== "object") {
    throw new Error(tr("empty charge status response", "充电状态响应为空"));
  }
  const get = (key, fallback) => {
    const entry = data[key];
    if (entry && typeof entry === "object" && "data" in entry) {
      return entry.data;
    }
    return fallback;
  };
  const num = (key, fallback) => {
    const value = Number(get(key, fallback));
    return Number.isFinite(value) ? value : fallback;
  };
  return {
    enabled: Boolean(get("Enabled", false)),
    paused: Boolean(get("Paused", false)),
    limit: Number(get("Limit", 80)),
    kernelAvailable: Boolean(get("KernelAvailable", false)),
    held: Boolean(get("Held", false)),
    holdReason: String(get("HoldReason", "")),
    bypass: Boolean(get("Bypass", false)),
    bypassIcl: num("BypassIcl", 0),
    capacity: num("Capacity", -1),
    batteryStatus: String(get("BatteryStatus", "Unknown")),
    tuning: {
      charge_fcc: num("ChargeFcc", TUNING_DEFAULTS.charge_fcc),
      fv_uv: num("FvUv", TUNING_DEFAULTS.fv_uv),
      fv_ffc_uv: num("FvFfcUv", TUNING_DEFAULTS.fv_ffc_uv),
      step_enable: Boolean(get("StepEnable", Boolean(TUNING_DEFAULTS.step_enable))),
      thermal_auto: Boolean(get("ThermalAuto", Boolean(TUNING_DEFAULTS.thermal_auto))),
      thermal_level: num("ThermalLevel", TUNING_DEFAULTS.thermal_level),
      recharge_delta: num("RechargeDelta", TUNING_DEFAULTS.recharge_delta),
    },
    effFcc: num("EffFcc", 0),
    effFv: num("EffFv", 0),
    fccSource: String(get("FccSource", "")),
    jeitaZone: num("JeitaZone", -1),
    error: String(get("Error", "")),
  };
}

function readStatus() {
  const result = run(["call", BUS_NAME, OBJECT_PATH, INTERFACE, "GetStatus"]);
  if (!result.success) {
    throw new Error((result.stderr || result.stdout || "busctl failed").trim());
  }
  return parseStatus(result.stdout);
}

function fallbackStatus(error) {
  return {
    enabled: false,
    paused: false,
    limit: 80,
    kernelAvailable: false,
    held: false,
    holdReason: "",
    bypass: false,
    bypassIcl: 0,
    capacity: -1,
    batteryStatus: "Unknown",
    tuning: {
      charge_fcc: TUNING_DEFAULTS.charge_fcc,
      fv_uv: TUNING_DEFAULTS.fv_uv,
      fv_ffc_uv: TUNING_DEFAULTS.fv_ffc_uv,
      step_enable: Boolean(TUNING_DEFAULTS.step_enable),
      thermal_auto: Boolean(TUNING_DEFAULTS.thermal_auto),
      thermal_level: TUNING_DEFAULTS.thermal_level,
      recharge_delta: TUNING_DEFAULTS.recharge_delta,
    },
    effFcc: 0,
    effFv: 0,
    fccSource: "",
    jeitaZone: -1,
    error: error,
  };
}

function describeControl(status) {
  if (!status.kernelAvailable) {
    return tr("Kernel charge control unavailable", "内核充电控制接口不可用");
  }
  if (!status.enabled) {
    return tr("Off (normal charging)", "关闭（正常充电）");
  }
  let label;
  if (status.holdReason === "paused") {
    label = tr("Paused", "已暂停");
  } else if (status.holdReason === "limit") {
    label = tr("Charge limit reached", "已达到充电上限");
  } else if (status.holdReason === "suspended") {
    label = tr("Held while suspended", "挂起期间保持");
  } else if (status.paused) {
    label = tr("Pause requested", "已请求暂停");
  } else {
    label = tr("Active, limit " + status.limit + "%", "已启用，上限 " + status.limit + "%");
  }
  if (status.bypass) {
    label += " · " + tr("Bypass", "旁路");
    if (status.bypassIcl > 0) {
      label += " " + (status.bypassIcl / 1000).toFixed(1) + " A";
    }
  }
  return label;
}

function batteryLabel(status) {
  if (status.capacity >= 0) {
    return status.capacity + "% (" + status.batteryStatus + ")";
  }
  return status.batteryStatus || tr("Unknown", "未知");
}

function curveStateLabel(status) {
  if (!status.kernelAvailable) {
    return tr("unavailable", "不可用");
  }
  const parts = [];
  if (status.effFcc > 0) {
    parts.push(tr("FCC ", "FCC ") + (status.effFcc / 1000000).toFixed(2) + " A");
  }
  if (status.effFv > 0) {
    parts.push(tr("FV ", "FV ") + (status.effFv / 1000000).toFixed(3) + " V");
  }
  if (status.fccSource) {
    parts.push(tr("source ", "来源 ") + status.fccSource);
  }
  if (status.jeitaZone >= 0) {
    parts.push(tr("JEITA zone ", "JEITA 温区 ") + status.jeitaZone);
  }
  return parts.length > 0 ? parts.join(" · ") : tr("no active limit reported", "未报告有效限制");
}

function roundTenth(value) {
  return Math.round(Number(value) * 10) / 10;
}
function roundHundredth(value) {
  return Math.round(Number(value) * 100) / 100;
}
function snapVolt(value) {
  const n = roundHundredth(value);
  return Math.min(4.79, Math.max(3.6, n));
}
function snapAmp(value) {
  const n = roundTenth(value);
  return Math.min(12.4, Math.max(0.3, n));
}

function tuningValues(source) {
  const t = source.tuning || source;
  return {
    chargeFcc: snapAmp(Number(t.charge_fcc) / 1000000),
    fvUv: snapVolt(Number(t.fv_uv) / 1000000),
    fvFfcUv: snapVolt(Number(t.fv_ffc_uv) / 1000000),
    stepEnable: Boolean(t.step_enable),
    thermalAuto: Boolean(t.thermal_auto),
    thermalLevel: Math.min(15, Math.max(0, Math.round(Number(t.thermal_level)))),
    rechargeDelta: Math.min(100, Math.max(1, Math.round(Number(t.recharge_delta)))),
  };
}

function controlValues(status, values) {
  const fromStatus = tuningValues(status);
  const pick = (id, fallback, convert) => {
    if (values && values[id] !== undefined) {
      return convert ? convert(values[id]) : values[id];
    }
    return fallback;
  };
  return {
    enabled: values && values.enabled !== undefined ? Boolean(values.enabled) : status.enabled,
    paused: values && values.paused !== undefined ? Boolean(values.paused) : status.paused,
    limit: String(LIMITS.indexOf(Number(values && values.limit !== undefined ? values.limit : status.limit)) >= 0
      ? Number(values && values.limit !== undefined ? values.limit : status.limit)
      : 80),
    chargeFcc: pick("chargeFcc", fromStatus.chargeFcc, snapAmp),
    fvUv: pick("fvUv", fromStatus.fvUv, snapVolt),
    fvFfcUv: pick("fvFfcUv", fromStatus.fvFfcUv, snapVolt),
    stepEnable: pick("stepEnable", fromStatus.stepEnable, Boolean),
    thermalAuto: pick("thermalAuto", fromStatus.thermalAuto, Boolean),
    thermalLevel: pick("thermalLevel", fromStatus.thermalLevel,
      (v) => Math.min(15, Math.max(0, Math.round(Number(v))))),
    rechargeDelta: pick("rechargeDelta", fromStatus.rechargeDelta,
      (v) => Math.min(100, Math.max(1, Math.round(Number(v))))),
  };
}

api.describe = (values) => {
  let status;
  try {
    status = readStatus();
  } catch (caught) {
    status = fallbackStatus(caught.message);
  }
  const current = controlValues(status, values);
  const statusItems = [
    {
      id: "battery",
      type: "info",
      title: text("Battery", "电池"),
      value: batteryLabel(status),
    },
    {
      id: "control",
      type: "info",
      title: text("Charging control", "充电控制"),
      description: text(
        "Status reported by org.elish.ChargeControl1.",
        "由 org.elish.ChargeControl1 报告的状态。"
      ),
      value: describeControl(status),
    },
  ];
  if (status.kernelAvailable) {
    statusItems.push({
      id: "curve-state",
      type: "info",
      title: text("Active charge curve", "当前充电曲线"),
      value: curveStateLabel(status),
    });
  }
  if (status.error) {
    statusItems.push({
      id: "backend-error",
      type: "info",
      title: text("Backend warning", "后端警告"),
      value: status.error,
    });
  }

  const settingItems = [
    {
      id: "enabled",
      type: "toggle",
      title: text("Enable charging control", "启用充电控制"),
      description: text(
        "Use the pause switch and charge limit below.",
        "使用下面的暂停开关和充电上限。"
      ),
      default: current.enabled,
    },
    {
      id: "paused",
      type: "toggle",
      title: text("Pause charging", "暂停充电"),
      description: text(
        "Stop charging now until this switch is turned off.",
        "立即停止充电，直到关闭此开关。"
      ),
      default: current.paused,
    },
    {
      id: "limit",
      type: "choice",
      title: text("Charge limit", "充电上限"),
      description: text(
        "Hold charging at this battery level.",
        "将充电保持在此电量。"
      ),
      default: current.limit,
      options: LIMITS.map((value) => ({
        value: String(value),
        label: value + "%",
      })),
    },
    {
      id: "apply",
      type: "action",
      title: text("Apply charging settings", "应用充电设置"),
      description: text(
        "Save the policy and apply it to the charge manager.",
        "保存策略并应用到充电管理芯片。"
      ),
      handler: "apply",
    },
    {
      id: "refresh",
      type: "action",
      title: text("Refresh status", "刷新状态"),
      description: text(
        "Reload the current charging state from the backend.",
        "从后端重新读取当前充电状态。"
      ),
      handler: "refresh",
    },
  ];

  const curveItems = [
    {
      id: "chargeFcc",
      type: "slider",
      title: text("Max charge current (A)", "最大充电电流 (A)"),
      description: text(
        "Writes charge_fcc. Keep the stock 12.4 A unless you need a lower limit.",
        "写入 charge_fcc。除非需要更低上限，否则保持默认 12.4 A。"
      ),
      min: 0.3,
      max: 12.4,
      step: 0.1,
      default: current.chargeFcc,
    },
    {
      id: "fvUv",
      type: "slider",
      title: text("Charge voltage (V)", "充电截止电压 (V)"),
      description: text(
        "Writes fv_uv (3.60–4.79 V, 10 mV steps).",
        "写入 fv_uv（3.60–4.79 V，10 mV 步进）。"
      ),
      min: 3.6,
      max: 4.79,
      step: 0.01,
      default: current.fvUv,
    },
    {
      id: "fvFfcUv",
      type: "slider",
      title: text("Fast-charge voltage (V)", "快充截止电压 (V)"),
      description: text(
        "Writes fv_ffc_uv (3.60–4.79 V, 10 mV steps).",
        "写入 fv_ffc_uv（3.60–4.79 V，10 mV 步进）。"
      ),
      min: 3.6,
      max: 4.79,
      step: 0.01,
      default: current.fvFfcUv,
    },
    {
      id: "stepEnable",
      type: "toggle",
      title: text("Voltage step charging", "电压阶梯充电"),
      description: text(
        "Writes step_enable; uses the kernel step-voltage tiers.",
        "写入 step_enable；使用内核电压阶梯限流。"
      ),
      default: current.stepEnable,
    },
    {
      id: "thermalAuto",
      type: "toggle",
      title: text("Automatic thermal throttling", "自动温控降流"),
      description: text(
        "Writes thermal_auto; follows the 16-level thermal table.",
        "写入 thermal_auto；按 16 档温控表自动降流。"
      ),
      default: current.thermalAuto,
    },
    {
      id: "thermalLevel",
      type: "slider",
      title: text("Manual thermal level", "手动温控档位"),
      description: text(
        "Writes thermal_level (0–15) when automatic throttling is off.",
        "自动温控关闭时写入 thermal_level（0–15）。"
      ),
      min: 0,
      max: 15,
      step: 1,
      default: current.thermalLevel,
    },
    {
      id: "rechargeDelta",
      type: "slider",
      title: text("Recharge delta (%)", "复充压差 (%)"),
      description: text(
        "Writes recharge_delta; restarts fast charging below topoff SOC minus this value.",
        "写入 recharge_delta；电量低于充满值减去该差值时重新快充。"
      ),
      min: 1,
      max: 100,
      step: 1,
      default: current.rechargeDelta,
    },
    {
      id: "applyCurve",
      type: "action",
      title: text("Apply charge curve", "应用充电曲线"),
      description: text(
        "Save and apply the charge-curve knobs to the charge manager.",
        "保存并应用充电曲线参数到充电管理芯片。"
      ),
      handler: "applyCurve",
    },
    {
      id: "resetCurve",
      type: "action",
      title: text("Reset charge curve", "恢复默认充电曲线"),
      description: text(
        "Restore the stock k81 charge-curve defaults.",
        "恢复原厂 k81 充电曲线默认值。"
      ),
      handler: "resetCurve",
    },
  ];

  return {
    pages: [
      {
        id: "main",
        title: text("Charging Control", "充电控制"),
        description: text(
          "Battery charge pause, limit and charge-curve control for Xiaomi Pad 5 Pro.",
          "小米平板 5 Pro 的电池充电暂停、上限与充电曲线控制。"
        ),
        sections: [
          {
            title: text("Status", "状态"),
            items: statusItems,
          },
          {
            title: text("Charging settings", "充电设置"),
            items: settingItems,
          },
          {
            title: text("Charge curve", "充电曲线"),
            items: curveItems,
          },
        ],
      },
    ],
  };
};

api.actions.apply = (values) => {
  const enabled = Boolean(values.enabled);
  const paused = Boolean(values.paused);
  const limit = LIMITS.indexOf(Number(values.limit)) >= 0 ? Number(values.limit) : 80;
  const result = run([
    "call", BUS_NAME, OBJECT_PATH, INTERFACE, "Apply",
    "bbu",
    enabled ? "true" : "false",
    paused ? "true" : "false",
    String(limit),
  ]);
  if (!result.success) {
    const message = (result.stderr || result.stdout || "busctl failed").trim();
    throw new Error(message);
  }
  return {
    ok: true,
    message: tr("Charging settings applied", "充电设置已应用"),
    values: {
      enabled: enabled,
      paused: paused,
      limit: String(limit),
    },
  };
};

function applyTuningValues(values) {
  const fcc = Math.round(snapAmp(values.chargeFcc) * 10) * 100000;
  const fv = Math.round(snapVolt(values.fvUv) * 100) * 10000;
  const fvFfc = Math.round(snapVolt(values.fvFfcUv) * 100) * 10000;
  const entries = [
    ["charge_fcc", "t", fcc],
    ["fv_uv", "t", fv],
    ["fv_ffc_uv", "t", fvFfc],
    ["step_enable", "t", values.stepEnable ? 1 : 0],
    ["thermal_auto", "t", values.thermalAuto ? 1 : 0],
    ["thermal_level", "t", Math.round(values.thermalLevel)],
    ["recharge_delta", "t", Math.round(values.rechargeDelta)],
  ];
  const args = [
    "call", BUS_NAME, OBJECT_PATH, INTERFACE, "ApplyTuning",
    "a{sv}", String(entries.length),
  ];
  for (const [key, type, value] of entries) {
    args.push(key, type, String(value));
  }
  const result = run(args);
  if (!result.success) {
    const message = (result.stderr || result.stdout || "busctl failed").trim();
    throw new Error(message);
  }
  return {
    chargeFcc: fcc / 1000000,
    fvUv: fv / 1000000,
    fvFfcUv: fvFfc / 1000000,
    stepEnable: Boolean(values.stepEnable),
    thermalAuto: Boolean(values.thermalAuto),
    thermalLevel: Math.round(values.thermalLevel),
    rechargeDelta: Math.round(values.rechargeDelta),
  };
}

api.actions.applyCurve = (values) => {
  let status;
  try {
    status = readStatus();
  } catch (caught) {
    status = fallbackStatus(caught.message);
  }
  const current = controlValues(status, values);
  const applied = applyTuningValues(current);
  return {
    ok: true,
    message: tr("Charge curve applied", "充电曲线已应用"),
    values: applied,
  };
};

api.actions.resetCurve = () => {
  const result = run(["call", BUS_NAME, OBJECT_PATH, INTERFACE, "ResetTuning"]);
  if (!result.success) {
    const message = (result.stderr || result.stdout || "busctl failed").trim();
    throw new Error(message);
  }
  const status = readStatus();
  return {
    ok: true,
    message: tr("Charge curve reset to defaults", "充电曲线已恢复默认"),
    values: tuningValues(status),
  };
};

api.actions.refresh = () => {
  const status = readStatus();
  const current = controlValues(status, null);
  return {
    ok: true,
    message: tr("Charging status refreshed", "充电状态已刷新"),
    values: {
      enabled: current.enabled,
      paused: current.paused,
      limit: current.limit,
      chargeFcc: current.chargeFcc,
      fvUv: current.fvUv,
      fvFfcUv: current.fvFfcUv,
      stepEnable: current.stepEnable,
      thermalAuto: current.thermalAuto,
      thermalLevel: current.thermalLevel,
      rechargeDelta: current.rechargeDelta,
    },
  };
};
