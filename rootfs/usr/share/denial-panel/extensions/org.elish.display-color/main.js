// Denial Panel extension: display color / HDR / Eye Care / CABC / Paper Mode.
//
// All operations are performed by the existing user-level elish-display-color
// CLI.  The extension only parses `status`, renders controls and invokes the
// CLI with validated values (no shell).
const api = globalThis.panel;

const CLI = "/usr/local/bin/elish-display-color";
const COLOR_MODES = ["original", "vivid", "p3", "warm", "cold", "off"];
const EYECARE_PRESETS = ["low", "medium", "high", "custom"];
const CABC_MODES = ["off", "ui", "still", "moving"];
const PAPER_MODES = ["off", "color", "bw"];
const TEMP_MIN = 4000;
const TEMP_MAX = 7000;

function zh() {
  return String(api.language).toLowerCase().startsWith("zh");
}
function tr(en, cn) {
  return zh() ? cn : en;
}
function text(en, cn) {
  return { en: en, "zh-Hans": cn };
}

function normalizeTemp(value) {
  const n = Math.round(Number(value));
  if (!Number.isFinite(n)) {
    return 4700;
  }
  return Math.max(TEMP_MIN, Math.min(TEMP_MAX, n));
}

function tempToPreset(temp) {
  const t = normalizeTemp(temp);
  if (t === 5500) {
    return "low";
  }
  if (t === 4700) {
    return "medium";
  }
  if (t === 4000) {
    return "high";
  }
  return "custom";
}

function runCli(args, timeoutMs) {
  return api.run(CLI, args, { timeoutMs: timeoutMs || 15000 });
}

function cliOutput(result) {
  return (result.stdout || result.stderr || "").trim();
}

function parseStatus(output) {
  const state = {
    panel: "unknown",
    backend: "colord",
    savedMode: "original",
    nightLightEnabled: false,
    nightLightTemp: 4700,
    cabcMode: "unavailable",
    cabcAvailable: false,
    hdrEnabled: false,
  };
  let inHdr = false;
  for (const raw of output.split(/\r?\n/)) {
    if (!raw.trim()) {
      continue;
    }
    if (inHdr && (raw.startsWith(" ") || raw.startsWith("\t"))) {
      const hdrLine = raw.trim();
      if (/color-mode\s*(?::|⇒|=>)\s*bt2100\b/i.test(hdrLine) ||
          /\bHDR:\s+\S+\s+on\b/i.test(hdrLine) ||
          /^\s*(?:hdr|enabled)\s*[:=]\s*(?:true|on|1)\b/i.test(hdrLine)) {
        state.hdrEnabled = true;
      }
      continue;
    }
    inHdr = false;
    const line = raw.trim();
    if (line === "hdr:") {
      inHdr = true;
    } else if (line.startsWith("panel:")) {
      const value = line.split(":", 2)[1].trim().toLowerCase();
      state.panel = value === "boe" || value === "csot" ? value : "unknown";
    } else if (line.startsWith("backend:")) {
      const value = line.split(":", 2)[1].trim().toLowerCase();
      state.backend = value === "denial" ? "denial" : "colord";
    } else if (line.startsWith("saved_mode:")) {
      let value = line.split(":", 2)[1].trim().toLowerCase();
      if (value === "original-srgb") {
        value = "original";
      }
      state.savedMode = COLOR_MODES.indexOf(value) >= 0 ? value : "original";
    } else if (line.startsWith("night_light:")) {
      const enabled = /enabled=(true|false)/i.exec(line);
      if (enabled) {
        state.nightLightEnabled = enabled[1].toLowerCase() === "true";
      }
      const temp = /temperature=(?:uint32\s+)?(\d+)/.exec(line);
      if (temp) {
        state.nightLightTemp = normalizeTemp(Number(temp[1]));
      }
    } else if (line.startsWith("cabc_mode:")) {
      const value = line.split(":", 2)[1].trim().split(/\s+/)[0].toLowerCase();
      if (CABC_MODES.indexOf(value) >= 0) {
        state.cabcMode = value;
        state.cabcAvailable = true;
      } else {
        state.cabcMode = "unavailable";
        state.cabcAvailable = false;
      }
    }
  }
  return state;
}

function readStatus() {
  const result = runCli(["status"]);
  if (!result.success) {
    throw new Error(cliOutput(result) || tr("status failed", "读取状态失败"));
  }
  return parseStatus(result.stdout);
}

function panelLabel(panel) {
  if (panel === "boe") {
    return "BOE NT36523";
  }
  if (panel === "csot") {
    return "CSOT NT36523";
  }
  return tr("Unknown", "未知");
}

function backendLabel(backend) {
  return backend === "denial"
    ? tr("Denial (denialctl)", "Denial（denialctl）")
    : tr("GNOME (colord + Night Light)", "GNOME（colord + 夜览）");
}

function choiceOptions(values, labels) {
  return values.map((value, index) => ({
    value: value,
    label: labels[index],
  }));
}

function applyCli(args, message) {
  const result = runCli(args);
  if (!result.success) {
    throw new Error(cliOutput(result) || tr("command failed", "命令执行失败"));
  }
  return {
    ok: true,
    message: message,
  };
}

function selectedValue(values, key, fallback, allowed) {
  const value = values[key];
  return typeof value === "string" && allowed.indexOf(value) >= 0 ? value : fallback;
}

api.describe = (values) => {
  let state;
  let error = "";
  try {
    state = readStatus();
  } catch (caught) {
    error = caught.message;
    state = {
      panel: "unknown",
      backend: "colord",
      savedMode: "original",
      nightLightEnabled: false,
      nightLightTemp: 4700,
      cabcMode: "unavailable",
      cabcAvailable: false,
      hdrEnabled: false,
    };
  }
  const mode = selectedValue(values, "mode", state.savedMode, COLOR_MODES);
  const eyecare = selectedValue(
    values,
    "eyecare",
    state.nightLightEnabled ? tempToPreset(state.nightLightTemp) : "off",
    ["off"].concat(EYECARE_PRESETS)
  );
  const temp = normalizeTemp(
    values.temp === undefined ? state.nightLightTemp : values.temp
  );
  const cabc = selectedValue(
    values,
    "cabc",
    state.cabcAvailable ? state.cabcMode : "off",
    CABC_MODES
  );
  const paper = selectedValue(values, "paper", "off", PAPER_MODES);
  const hdr = values.hdr === undefined ? state.hdrEnabled : Boolean(values.hdr);

  const sections = [
    {
      title: text("Hardware & Session", "硬件与会话"),
      items: [
        {
          id: "panel",
          type: "info",
          title: text("Panel", "屏幕面板"),
          value: panelLabel(state.panel),
        },
        {
          id: "backend",
          type: "info",
          title: text("Active backend", "当前后端"),
          value: backendLabel(state.backend),
        },
      ],
    },
    {
      title: text("Color Mode", "色彩模式"),
      items: [
        {
          id: "mode",
          type: "choice",
          title: text("Color profile", "色彩配置"),
          default: state.savedMode,
          options: choiceOptions(COLOR_MODES, [
            text("Original sRGB", "原色 sRGB"),
            text("Vivid", "生动"),
            text("Display P3", "Display P3"),
            text("Warm", "暖色"),
            text("Cold", "冷色"),
            text("Off (uncalibrated)", "关闭校色"),
          ]),
        },
        {
          id: "apply-mode",
          type: "action",
          title: text("Apply color mode", "应用色彩模式"),
          handler: "applyMode",
        },
      ],
    },
    {
      title: text("HDR", "HDR 显示"),
      items: [
        {
          id: "hdr",
          type: "toggle",
          title: text("HDR mode (BT.2100 PQ)", "HDR 模式（BT.2100 PQ）"),
          description: text(
            state.backend === "denial"
              ? "Denial: sRGB tone-mapped HDR output (203 nit white)."
              : "GNOME: hardware 500 cd/m² P3 tone-map (hdr_curve=4).",
            state.backend === "denial"
              ? "Denial：sRGB 色调映射 HDR 输出（203 nit 白点）。"
              : "GNOME：硬件 500 cd/m² P3 色调映射（hdr_curve=4）。"
          ),
          default: state.hdrEnabled,
        },
        {
          id: "apply-hdr",
          type: "action",
          title: text("Apply HDR", "应用 HDR"),
          handler: "applyHdr",
        },
      ],
    },
    {
      title: text("Eye Care / Night Light", "护眼模式 / 夜览"),
      items: [
        {
          id: "eyecare",
          type: "choice",
          title: text("Eye Care", "护眼模式"),
          description: text(
            "Low 5500 K · Medium 4700 K · High 4000 K; Custom uses the slider below.",
            "低 5500 K · 中 4700 K · 高 4000 K；自定义使用下方滑条。"
          ),
          default: eyecare,
          options: choiceOptions(["off"].concat(EYECARE_PRESETS), [
            text("Off", "关闭"),
            text("5500 K", "5500 K"),
            text("4700 K", "4700 K"),
            text("4000 K", "4000 K"),
            text("Custom", "自定义"),
          ]),
        },
        {
          id: "temp",
          type: "slider",
          title: text("Custom color temperature (K)", "自定义色温 (K)"),
          min: TEMP_MIN,
          max: TEMP_MAX,
          step: 100,
          default: temp,
        },
        {
          id: "apply-eyecare",
          type: "action",
          title: text("Apply Eye Care", "应用护眼模式"),
          handler: "applyEyecare",
        },
      ],
    },
    {
      title: text("Panel CABC", "面板动态背光 (CABC)"),
      items: [
        {
          id: "cabc",
          type: "choice",
          title: text("CABC mode", "CABC 模式"),
          description: state.cabcAvailable
            ? text(
                "Requires kernel patch 0029 and video group permission.",
                "需要内核补丁 0029 与 video 用户组权限。"
              )
            : text(
                "Unavailable (cabc_mode sysfs node not found).",
                "不可用（未找到 cabc_mode sysfs 节点）。"
              ),
          default: cabc,
          options: choiceOptions(CABC_MODES, [
            text("Off", "关闭"),
            text("UI", "界面 (UI)"),
            text("Still Image", "静态图像"),
            text("Moving Video", "动态视频"),
          ]),
        },
        {
          id: "apply-cabc",
          type: "action",
          title: text("Apply CABC", "应用 CABC"),
          handler: "applyCabc",
        },
      ],
    },
  ];

  if (state.backend === "denial") {
    sections.push({
      title: text("Paper Reading Mode", "纸质护眼模式"),
      items: [
        {
          id: "paper",
          type: "choice",
          title: text("Paper mode", "纸质模式"),
          default: paper,
          options: choiceOptions(PAPER_MODES, [
            text("Off", "关闭"),
            text("Color Paper", "彩色纸质"),
            text("Black & White", "黑白纸质"),
          ]),
        },
        {
          id: "apply-paper",
          type: "action",
          title: text("Apply paper mode", "应用纸质模式"),
          handler: "applyPaper",
        },
      ],
    });
  }

  if (error) {
    sections.unshift({
      title: text("Warning", "警告"),
      items: [
        {
          id: "status-error",
          type: "info",
          title: text("Status unavailable", "无法读取状态"),
          value: error,
        },
      ],
    });
  }

  sections.push({
    title: text("Reset", "恢复"),
    items: [
      {
        id: "reset",
        type: "action",
        title: text("Restore stock defaults", "恢复原厂默认设置"),
        description: text(
          "Restore original sRGB, disable HDR, Eye Care and CABC.",
          "恢复原厂 sRGB 校准，关闭 HDR、护眼和 CABC。"
        ),
        handler: "reset",
      },
    ],
  });

  return {
    pages: [
      {
        id: "main",
        title: text("Display Color", "屏幕色彩"),
        description: text(
          "Stock display color calibration, HDR, Eye Care and panel controls.",
          "原厂屏幕校色、HDR、护眼模式与面板控制。"
        ),
        sections: sections,
      },
    ],
  };
};

api.actions.applyMode = (values) => {
  const mode = selectedValue(values, "mode", "original", COLOR_MODES);
  return applyCli(["mode", mode], tr("Applied: " + mode, "已应用：" + mode));
};

api.actions.applyHdr = (values) => {
  const on = Boolean(values.hdr);
  return applyCli(
    ["hdr", on ? "on" : "off"],
    tr("Applied: HDR " + (on ? "on" : "off"), "已应用：HDR " + (on ? "开启" : "关闭"))
  );
};

api.actions.applyEyecare = (values) => {
  const preset = selectedValue(
    values,
    "eyecare",
    "off",
    ["off"].concat(EYECARE_PRESETS)
  );
  if (preset === "off") {
    return applyCli(["eyecare", "off"], tr("Eye Care off", "护眼模式已关闭"));
  }
  if (preset === "custom") {
    const temp = normalizeTemp(values.temp === undefined ? 4700 : values.temp);
    return applyCli(
      ["eyecare", "custom", String(temp)],
      tr("Applied: " + temp + " K", "已应用：" + temp + " K")
    );
  }
  return applyCli(["eyecare", preset], tr("Applied: " + preset, "已应用：" + preset));
};

api.actions.applyCabc = (values) => {
  const mode = selectedValue(values, "cabc", "ui", CABC_MODES);
  return applyCli(["cabc", mode], tr("Applied: CABC " + mode, "已应用：CABC " + mode));
};

api.actions.applyPaper = (values) => {
  const mode = selectedValue(values, "paper", "off", PAPER_MODES);
  return applyCli(["paper", mode], tr("Applied: paper " + mode, "已应用：纸质 " + mode));
};

api.actions.reset = () => {
  return applyCli(["reset"], tr("Restored stock defaults", "已恢复原厂默认设置"));
};
