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
 * 命名规则：大驼峰（PascalCase），由原 domain.object.verb 去点号逐段首字母大写而来
 * =========================================================================== */
namespace events {
inline constexpr const char *kAppReady = "AppReady";
inline constexpr const char *kConnState = "ConnState";
inline constexpr const char *kAuthOk = "AuthOk";
inline constexpr const char *kConvCreated = "ConvCreated";
inline constexpr const char *kConvUpdated = "ConvUpdated";
inline constexpr const char *kConvOpened = "ConvOpened";
inline constexpr const char *kPresenceChanged = "PresenceChanged";
inline constexpr const char *kMessageInbound = "ChatMessageInbound";
inline constexpr const char *kMessageOutbound = "ChatMessageOutbound";
inline constexpr const char *kMessageAcked = "ChatMessageAcked";
inline constexpr const char *kFileUploaded = "FileUploaded"; // 已废弃（2026-12-29 起宿主不再发布）
inline constexpr const char *kFileProgress = "FileProgress"; // 已废弃（同上）
inline constexpr const char *kThemeChanged = "ThemeChanged";
inline constexpr const char *kPluginError = "PluginError";
} // namespace events

/* ===========================================================================
 * UI 槽位（v1 只开这 6 个；槽位名一旦发布不可改名）
 * =========================================================================== */
namespace slotIds {
inline constexpr const char *kMenuServices = "MenuServices";
inline constexpr const char *kMenuTray = "MenuTray";
inline constexpr const char *kTabsRight = "TabsRight";
inline constexpr const char *kStatusBarLeft = "StatusbarLeft";
inline constexpr const char *kStatusBarRight = "StatusbarRight";
inline constexpr const char *kComposerToolbar = "ChatComposerToolbar";
} // namespace slotIds

/* ===========================================================================
 * 权限（plugin.json 的 permissions 数组）
 * =========================================================================== */
namespace permissions {
inline constexpr const char *kFsReadPlugin = "FsReadPlugin";
inline constexpr const char *kFsReadAppData = "FsReadAppdata";
inline constexpr const char *kFsWriteAppData = "FsWriteAppdata";
inline constexpr const char *kNetListen = "NetListen";
inline constexpr const char *kNetConnect = "NetConnect";
inline constexpr const char *kChatRead = "ChatRead";
inline constexpr const char *kChatSendAsUser = "ChatSendAsUser";
inline constexpr const char *kNotify = "Notify";
inline constexpr const char *kProcessSpawn = "ProcessSpawn";
inline constexpr const char *kClipboard = "Clipboard";
/** 使用文件传输：host.file.* 全部方法 + 读取文件服务会话参数 */
inline constexpr const char *kFileTransfer = "FileTransfer";
/** 调用其他插件声明并注册的能力（HostCapabilityCall） */
inline constexpr const char *kCapabilityCall = "CapabilityCall";
} // namespace permissions

/* ===========================================================================
 * RPC 方法名（v1 冻结，见 docs/plugin-api.md 第 1 节）
 * =========================================================================== */
namespace methods {
// plugin → host
inline constexpr const char *kPluginHello = "PluginHello";
inline constexpr const char *kHostLog = "HostLog";
inline constexpr const char *kHostNotify = "HostNotify";
inline constexpr const char *kConvList = "ConvList";
inline constexpr const char *kChatHistory = "ChatHistory";
inline constexpr const char *kChatSendAsUser = "ChatSendAsUser";
inline constexpr const char *kUiStatusBarSet = "UiStatusbarSet";
inline constexpr const char *kUiPanelUpdate = "UiPanelUpdate";
inline constexpr const char *kHostConfigGet = "HostConfigGet";
inline constexpr const char *kHostConfigSet = "HostConfigSet";
inline constexpr const char *kHostStorageGet = "HostStorageGet";
inline constexpr const char *kHostStorageSet = "HostStorageSet";
inline constexpr const char *kHostStop = "HostStop";

// 插件间能力调用（P1）
inline constexpr const char *kHostCapabilityList = "HostCapabilityList";
inline constexpr const char *kHostCapabilityCall = "HostCapabilityCall";

// 文件传输宿主能力（host.file.*，权限 FileTransfer）：会话参数 / 文件对话框 / 发送文件消息；HostFileUpload/Download 已废弃
inline constexpr const char *kHostFileService = "HostFileService";
inline constexpr const char *kHostFilePickOpen = "HostFilePickOpen";
inline constexpr const char *kHostFilePickSave = "HostFilePickSave";
inline constexpr const char *kHostFileSendAsMessage = "HostFileSendAsMessage";
inline constexpr const char *kHostFileUpload = "HostFileUpload"; // 已废弃（2026-12-29 起宿主不再实现，调用返回 -32601；保留常量兼容 v1）
inline constexpr const char *kHostFileDownload = "HostFileDownload"; // 已废弃（同上）

// host → plugin
inline constexpr const char *kHostWelcome = "HostWelcome";
inline constexpr const char *kHostEvent = "HostEvent";
inline constexpr const char *kHostPipelineInvoke = "HostPipelineInvoke";
inline constexpr const char *kHostUiAction = "HostUiAction";
inline constexpr const char *kHostCommandInvoke = "HostCommandInvoke";
inline constexpr const char *kHostMessageAction = "HostMessageAction";
inline constexpr const char *kHostCardAction = "HostCardAction";
inline constexpr const char *kHostCapabilityInvoke = "HostCapabilityInvoke";
inline constexpr const char *kHostSchedule = "HostSchedule";
inline constexpr const char *kHostUnschedule = "HostUnschedule";
inline constexpr const char *kHostScheduleTick = "HostScheduleTick";
inline constexpr const char *kHostPing = "HostPing";
inline constexpr const char *kHostShutdown = "HostShutdown";
inline constexpr const char *kHostPanelPull = "HostPanelPull";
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
