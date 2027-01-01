// Denial Panel extension: dual-boot next-boot selector.
//
// Writing the kShim request page needs root, so the extension calls the
// org.elish.BootControl1 system D-Bus service, which validates the caller via
// polkit and wraps elish-next-boot.  The panel script itself never escalates.
const api = globalThis.panel;

const BUS_NAME = "org.elish.BootControl";
const OBJECT_PATH = "/org/elish/BootControl";
const INTERFACE = "org.elish.BootControl1";
const BUSCTL = "/usr/bin/busctl";
const TARGETS = ["android", "uefi", "auto"];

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
  return api.run(BUSCTL, ["--json=short"].concat(args), { timeoutMs: timeoutMs || 5000 });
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
    throw new Error(tr("empty boot status response", "启动状态响应为空"));
  }
  const get = (key, fallback) => {
    const entry = data[key];
    if (entry && typeof entry === "object" && "data" in entry) {
      return entry.data;
    }
    return fallback;
  };
  return {
    slot: String(get("Slot", "unknown")),
    device: String(get("Device", "")),
    combined: Boolean(get("Combined", false)),
    requestAvailable: Boolean(get("RequestAvailable", false)),
    requestValid: Boolean(get("RequestValid", false)),
    requestTarget: String(get("RequestTarget", "none")),
    requestGeneration: Number(get("RequestGeneration", 0)),
    defaultName: String(get("DefaultName", "")),
    timeoutMs: Number(get("TimeoutMs", 0)),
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

function targetLabel(target) {
  if (target === "android") {
    return tr("Android", "Android");
  }
  if (target === "uefi") {
    return tr("UEFI / Linux", "UEFI / Linux");
  }
  if (target === "auto") {
    return tr("Automatic (boot menu)", "自动（启动菜单）");
  }
  return tr("None (boot menu default)", "无（启动菜单默认）");
}

function describeRequest(status) {
  if (!status.requestAvailable) {
    return tr(
      "No kShim request page found (is the boot module installed?)",
      "未找到 kShim 请求页（是否已安装启动模块？）"
    );
  }
  if (!status.requestValid) {
    return tr("No valid pending request (boot menu default applies)", "没有有效的待执行请求（使用启动菜单默认项）");
  }
  return targetLabel(status.requestTarget) +
    " · " +
    tr("generation ", "代次 ") +
    status.requestGeneration;
}

api.describe = (values) => {
  let status;
  let error = "";
  try {
    status = readStatus();
  } catch (caught) {
    error = caught.message;
    status = {
      slot: "unknown",
      device: "",
      combined: false,
      requestAvailable: false,
      requestValid: false,
      requestTarget: "none",
      requestGeneration: 0,
      defaultName: "",
      timeoutMs: 0,
      error: error,
    };
  }
  const pending = TARGETS.indexOf(values.target) >= 0 ? values.target : "android";
  const reboot = values.reboot === undefined ? false : Boolean(values.reboot);

  const infoItems = [
    {
      id: "slot",
      type: "info",
      title: text("Active boot slot", "当前启动槽"),
      value: status.slot === "unknown"
        ? tr("Unknown", "未知")
        : status.slot + (status.device ? " (" + status.device + ")" : ""),
    },
    {
      id: "request",
      type: "info",
      title: text("Pending boot request", "待执行启动请求"),
      value: describeRequest(status),
    },
    {
      id: "default",
      type: "info",
      title: text("Manifest default", "清单默认项"),
      description: text(
        "Boot menu timeout: " + (status.timeoutMs ? (status.timeoutMs / 1000) + " s" : "unknown"),
        "启动菜单超时：" + (status.timeoutMs ? (status.timeoutMs / 1000) + " 秒" : "未知")
      ),
      value: status.defaultName || tr("unknown", "未知"),
    },
  ];
  if (error) {
    infoItems.push({
      id: "status-error",
      type: "info",
      title: text("Service error", "服务错误"),
      value: error,
    });
  }

  const items = [
    ...infoItems,
    {
      id: "target",
      type: "choice",
      title: text("Next boot target", "下次启动目标"),
      description: text(
        "A valid request page skips the boot menu and starts the selected target directly.",
        "有效请求页会跳过启动菜单，直接启动所选目标。"
      ),
      default: "android",
      options: [
        { value: "android", label: text("Android", "Android") },
        { value: "uefi", label: text("UEFI / Linux", "UEFI / Linux") },
        { value: "auto", label: text("Automatic (boot menu)", "自动（启动菜单）") },
      ],
    },
    {
      id: "reboot",
      type: "toggle",
      title: text("Reboot after writing", "写入后立即重启"),
      description: text(
        "Requires explicit confirmation below; the panel does not reboot until the action runs.",
        "需要在下方明确确认；只有执行动作后才会重启。"
      ),
      default: false,
    },
    {
      id: "write",
      type: "action",
      title: text("Write boot request", "写入启动请求"),
      description: text(
        "Writes the 4 KiB kShim request page; does not switch A/B slots or flash partitions.",
        "写入 4 KiB kShim 请求页；不会切换 A/B 槽或刷写分区。"
      ),
      handler: "write",
    },
  ];

  return {
    pages: [
      {
        id: "main",
        title: text("Next Boot", "双系统启动"),
        description: text(
          "Select the next boot target for the kShim + UEFI combined boot image.",
          "为 kShim + UEFI 合体启动镜像选择下次启动目标。"
        ),
        sections: [
          {
            title: text("Status", "状态"),
            items: infoItems,
          },
          {
            title: text("Request", "请求"),
            items: items.slice(infoItems.length),
          },
        ],
      },
    ],
  };
};

api.actions.write = (values) => {
  const target = TARGETS.indexOf(values.target) >= 0 ? values.target : "android";
  const reboot = Boolean(values.reboot);
  const result = run([
    "call", BUS_NAME, OBJECT_PATH, INTERFACE, "SetRequest",
    "sb", target, reboot ? "true" : "false",
  ], 30000);
  if (!result.success) {
    throw new Error((result.stderr || result.stdout || "busctl failed").trim());
  }
  return {
    ok: true,
    message: reboot
      ? tr(
          "Request written for " + target + "; rebooting",
          "已写入 " + target + " 启动请求；正在重启"
        )
      : tr(
          "Request written for " + target + "; reboot to apply",
          "已写入 " + target + " 启动请求；重启后生效"
        ),
    values: { target: target, reboot: reboot },
  };
};
