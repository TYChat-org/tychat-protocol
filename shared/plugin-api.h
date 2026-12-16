#pragma once

/**
 * XPR 插件契约常量（apiVersion = 1）—— 代码与文档的唯一出处。
 *
 * 规则：
 *   1. 这里的每个常量都是**对外契约**：插件作者按 docs/plugin-api.md 编写插件，
 *      而该文档列出的名字必须与本文件逐字一致。
 *   2. 任何改名、删除、语义变化都是破坏性变更，必须递增 XPR_API_VERSION。
 *   3. 本文件只放常量，不放 Qt 类型，以便 Node / C# / 其他语言的插件作者直接阅读。
 *
 * 说明：文档建议把本文件放在 shared/ 是为了与 shared/protocol.md 并列；
 *       受构建约束（只能用不含中文的相对路径 -I../shared），位置在 shared/，
 *       由 client 侧以 "plugin-api.h" 引入。
 */

namespace xpr {

/** 插件契约版本。插件在 plugin.json 的 "apiVersion" 里声明，缺失按 1 处理。 */
inline constexpr int kApiVersion = 1;

/** plugin.json 读取上限，超限视为非法清单。 */
inline constexpr int kMaxManifestBytes = 64 * 1024;

/** 路径变量（plugin.json 里 ui.menu[].target / 菜单 target 可用）。 */
inline constexpr const char *kPathVariables[] = {
    "APPDATA",
    "LOCALAPPDATA",
    "PROGRAMFILES",
    "PROGRAMFILES(X86)",
    "PROGRAMDATA",
    "SYSTEMROOT",
    "PUBLIC",
    "USERPROFILE",
    "TEMP",
};

/* ===========================================================================
 * 事件主题（host → plugin）
 * 命名规则：domain.object.verb
 * =========================================================================== */
namespace events {
inline constexpr const char *kAppReady = "app.ready";
inline constexpr const char *kConnState = "conn.state";
inline constexpr const char *kAuthOk = "auth.ok";
inline constexpr const char *kConvCreated = "conv.created";
inline constexpr const char *kConvUpdated = "conv.updated";
inline constexpr const char *kConvOpened = "conv.opened";
inline constexpr const char *kPresenceChanged = "presence.changed";
inline constexpr const char *kMessageInbound = "chat.message.inbound";
inline constexpr const char *kMessageOutbound = "chat.message.outbound";
inline constexpr const char *kMessageAcked = "chat.message.acked";
inline constexpr const char *kFileUploaded = "file.uploaded";
inline constexpr const char *kFileProgress = "file.progress";
inline constexpr const char *kThemeChanged = "theme.changed";
inline constexpr const char *kPluginError = "plugin.error";
} // namespace events

/* ===========================================================================
 * UI 槽位（v1 只开这 6 个；槽位名一旦发布不可改名）
 * =========================================================================== */
namespace slotIds {
inline constexpr const char *kMenuServices = "menu.services";
inline constexpr const char *kMenuTray = "menu.tray";
inline constexpr const char *kTabsRight = "tabs.right";
inline constexpr const char *kStatusBarLeft = "statusbar.left";
inline constexpr const char *kStatusBarRight = "statusbar.right";
inline constexpr const char *kComposerToolbar = "chat.composer.toolbar";
} // namespace slotIds

/* ===========================================================================
 * 权限（plugin.json 的 permissions 数组）
 * =========================================================================== */
namespace permissions {
inline constexpr const char *kFsReadPlugin = "fs.read:plugin";
inline constexpr const char *kFsReadAppData = "fs.read:appdata";
inline constexpr const char *kFsWriteAppData = "fs.write:appdata";
inline constexpr const char *kNetListen = "net.listen";
inline constexpr const char *kNetConnect = "net.connect";
inline constexpr const char *kChatRead = "chat.read";
inline constexpr const char *kChatSendAsUser = "chat.sendAsUser";
inline constexpr const char *kNotify = "notify";
inline constexpr const char *kProcessSpawn = "process.spawn";
inline constexpr const char *kClipboard = "clipboard";
/** 使用文件传输：host.file.* 全部方法 + 读取文件服务会话参数 */
inline constexpr const char *kFileTransfer = "file.transfer";
} // namespace permissions

/* ===========================================================================
 * RPC 方法名（v1 冻结，见 docs/plugin-api.md 第 1 节）
 * =========================================================================== */
namespace methods {
// plugin → host
inline constexpr const char *kPluginHello = "plugin.hello";
inline constexpr const char *kHostLog = "host.log";
inline constexpr const char *kHostNotify = "host.notify";
inline constexpr const char *kConvList = "conv.list";
inline constexpr const char *kChatHistory = "chat.history";
inline constexpr const char *kChatSendAsUser = "chat.sendAsUser";
inline constexpr const char *kUiStatusBarSet = "ui.statusbar.set";
inline constexpr const char *kUiPanelUpdate = "ui.panel.update";
inline constexpr const char *kHostConfigGet = "host.config.get";
inline constexpr const char *kHostConfigSet = "host.config.set";
inline constexpr const char *kHostStorageGet = "host.storage.get";
inline constexpr const char *kHostStorageSet = "host.storage.set";
inline constexpr const char *kHostStop = "host.stop";

// 文件传输（宿主代理 host.file.*）：会话参数 / 文件对话框 / 发送文件消息 / 代理传输
inline constexpr const char *kHostFileService = "host.file.service";
inline constexpr const char *kHostFilePickOpen = "host.file.pickOpen";
inline constexpr const char *kHostFilePickSave = "host.file.pickSave";
inline constexpr const char *kHostFileSendAsMessage = "host.file.sendAsMessage";
inline constexpr const char *kHostFileUpload = "host.file.upload";
inline constexpr const char *kHostFileDownload = "host.file.download";

// host → plugin
inline constexpr const char *kHostWelcome = "host.welcome";
inline constexpr const char *kHostEvent = "host.event";
inline constexpr const char *kHostPipelineInvoke = "host.pipeline.invoke";
inline constexpr const char *kHostUiAction = "host.ui.action";
inline constexpr const char *kHostPing = "host.ping";
inline constexpr const char *kHostShutdown = "host.shutdown";
inline constexpr const char *kHostPanelPull = "host.panel.pull";
} // namespace methods

/* ===========================================================================
 * JSON-RPC 错误码
 * =========================================================================== */
namespace errors {
inline constexpr int kParseError = -32600;      // 非法请求
inline constexpr int kMethodNotFound = -32601;  // 方法不存在
inline constexpr int kInvalidParams = -32602;   // 参数错误
inline constexpr int kTimeout = -32001;         // 超时
inline constexpr int kPermissionDenied = -32003;// 权限不足
inline constexpr int kInvalidState = -32004;    // 状态不允许
inline constexpr int kNotFound = -32005;        // 资源不存在
} // namespace errors

} // namespace xpr
