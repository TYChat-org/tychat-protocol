# XPR 插件 API 契约 v1（已冻结）

> 状态：**FROZEN · apiVersion = 1**（2026-12-14）
> 代码中的常量唯一出处：`shared/plugin-api.h`。本文件与它逐字对应，任何不一致都算 bug。
> 变更规则：改名 / 删除 / 语义变化 → 必须递增 `XPR_API_VERSION`；**新增**方法或事件可在 v1 内兼容发布。

---

## 0. 契约总览

```
主程序（内核 XPR）
   │  ① 静态声明   plugin.json 的 contributes / permissions / subscriptions
   │  ② 单向通知   host → plugin：HostEvent / HostWelcome / HostShutdown / HostPing
   │  ③ 请求响应   plugin → host：HostLog / ChatSendAsUser / UiPanelUpdate …
   ▼
插件进程（NDJSON over stdin/stdout）
```

### 0.1 通道规则（写死，不得变通）

| 规则 | 说明 |
|---|---|
| 编码 | 一行一个 UTF-8 JSON 对象，`\n` 分隔（NDJSON） |
| 通道 | `stdin` = host→plugin，`stdout` = plugin→host |
| stdout 纪律 | **只允许**出现协议帧。人类可读日志必须走 `stderr` |
| stderr | 内核逐行收进日志，最多保留 2000 行，不解析 |
| 非 JSON 行 | 在 `stdout` 上出现时当日志收录，不判错（容忍不听话的插件） |
| 单行上限 | 1 MiB，超限断开连接并记 `Failed` |
| 编码版本 | `"jsonrpc": "2.0"` 必填 |

### 0.2 执行模型（P0-4 结论）

| 机制 | 模型 | 预算 | 失败处理 |
|---|---|---|---|
| 事件 `HostEvent` | **异步投递**，不等回包 | 主线程只入队，< 1 ms | 队列积压丢最旧 + 记 `PluginError` |
| 管道 `HostPipelineInvoke` | **同步**（按优先级串行） | 单插件 80 ms（`kPipelinePluginTimeoutMs`）＋调用方总预算（Outbound 120 ms） | 超时按 `pass` 放行；**客户端 `PipelineService` 有超时计数/熔断**：连续超时 3 次 → 熔断该插件 30 s（期间从参与者中跳过，到期自动恢复；成功回包清零计数）；并发请求进入上限 4 的 FIFO 队列，满则立即回 `busy=true` 明确拒绝 |
| 请求 `plugin → host` | 异步，带超时 | 默认 10 s | 超时回 `-32001` |

> **红线：任何在内核主线程上等待插件回包的代码路径都是 bug。**

---

## 1. 方法表（RPC）

### 1.1 plugin → host（插件发起）

| 方法 | 权限 | params | result | 说明 |
|---|---|---|---|---|
| `PluginHello` | — | `{apiVersion:int, pluginVersion:string}` | `HostWelcome` 由内核回发 | **握手唯一入口**，必须在进程启动后 5 s 内发出 |
| `HostLog` | — | `{level:"debug"\|"info"\|"warn"\|"error", message:string}` | `{}` | 写入内核日志 |
| `HostNotify` | `Notify` | `{title:string, body:string}` | `{}` | 桌面通知 |
| `ConvList` | `ChatRead` | `{}` | `{conversations:[...]}` | 会话列表，字段见 §5 |
| `ChatHistory` | `ChatRead` | `{conversationId:string, before?:int, limit?:int}` | `{messages:[...]}` | 历史消息 |
| `ChatSendAsUser` | `ChatSendAsUser` | `{conversationId:string, text:string}` | `{id:string, seq:int}` | **代用户发消息**：默认不授予，见 §4.2 |
| `UiStatusbarSet` | — | `{slot:"StatusbarLeft"\|"StatusbarRight", text:string, ttlMs?:int}` | `{}` | 状态栏文本 |
| `UiPanelUpdate` | — | `{panelId:string, kind:"html"\|"kv", ...}` | `{}` | 刷新自己的面板，schema 见 §6.2 |
| `HostConfigGet` | — | `{key:string}` | `{value:any}` | 插件私有配置（`QSettings: plugins/<id>/`） |
| `HostSchedule` | — | `{name:string, intervalMs:int, once?:boolean, payload?:any, id?:string}` | `{id:string}` | **服务端（hub 内核）**：注册定时任务（`intervalMs` 1000..86400000；每插件最多 32 个；同 id 覆盖；插件停用时内核清理） |
| `HostUnschedule` | — | `{id:string}` | `{}` | **服务端（hub 内核）**：取消定时任务 |
| `HostConfigSet` | — | `{key:string, value:any}` | `{}` | 写插件私有配置 |
| `HostStorageGet` | `FsReadAppdata` | `{key:string}` | `{value:any}` | 私有 KV 存储 |
| `HostStorageSet` | `FsWriteAppdata` | `{key:string, value:any}` | `{}` | 私有 KV 存储 |
| `HostStop` | — | `{}` | `{}` | 请求内核停止自己（优雅退出） |
| `HostFileService` | `FileTransfer` | `{}` | `{host,port,token,maxSize}` 或 `{}` | 文件服务会话参数（契约见 [file-transfer-contract.md](file-transfer-contract.md)） |
| `HostFilePickOpen` | `FileTransfer` | `{}` | `{path}` 或 `{cancelled:true}` | 宿主弹选择文件对话框 |
| `HostFilePickSave` | `FileTransfer` | `{suggestedName?}` | `{path}` 或 `{cancelled:true}` | 宿主弹保存文件对话框 |
| `HostFileSendAsMessage` | `FileTransfer` | `{conversationId, file}` | `{id}` | 发送 `kind=file` 文件消息 |
| `HostFileUpload` | `FileTransfer` | `{path}` | `{ok:true, meta}` / 错误 | **已废弃**（2026-12-29 起宿主不再实现，调用返回 `-32601`；常量保留兼容 v1）；请用 `HostFileService` 取参数后自实现 HTTP（见 [file-transfer-contract.md](file-transfer-contract.md)） |
| `HostFileDownload` | `FileTransfer` | `{fileId, savePath}` | `{ok:true, savePath}` / 错误 | **已废弃**（2026-12-29 起宿主不再实现，调用返回 `-32601`；同上） |
| `HostCapabilityList` | — | `{}` | `{capabilities:[{name, pluginId, ready}]}` | 列出已声明能力及提供者（同名能力先扫描到者生效） |
| `HostCapabilityCall` | `CapabilityCall` | `{capability:string, params?:object}` | 任意对象结果 | 调用其他插件提供的能力（见 §6.5）；超时 5 s |

### 1.2 host → plugin（内核发起）

| 方法 | 类型 | params | 说明 |
|---|---|---|---|
| `HostWelcome` | 通知 | `{apiVersion:int, pluginId:string, permissions:[string], capabilities:[string], slots:[string]}` | 握手成功回执；收到后插件可开始发请求 |
| `HostEvent` | 通知 | `{topic:string, payload:object, ts:int}` | 订阅事件推送，payload 见 §2 |
| `HostPipelineInvoke` | **请求** | `{stage:"Inbound"\|"Outbound", message:object}` | 管道中间件；单插件超时 80 ms（超出按 pass 放行） |
| `HostPanelPull` | 请求 | `{panelId:string}` | 面板首次可见时由内核发起；插件回 `{}` 并用 `UiPanelUpdate` 推送数据（超时 5 s） |
| `HostUiAction` | 请求 | `{slot:string, actionId:string, context?:object}` | 用户触发插件动作（见 §6.2 `xpr://action/<actionId>` 链接）；返回 `{}` 或 `{insertText:string}`（超时 5 s） |
| `HostCommandInvoke` | 请求 | `{command:string, args:string, conversationId?:string}` | 斜杠命令（见 §6.4）：用户输入 `/name args` 且命中 `contributes.commands` 时由内核发起；返回 `{text?}` / `{handled?:true}`（超时 5 s） |
| `HostMessageAction` | 请求 | `{action:string, message:{id,sender,text,replyTo?,via?,seq?,ts?,kind?:"text"\|"file",file?:{id,name,size,mime?,sha256?}}}` | 消息右键动作（见 §6.6）：用户在消息上选择插件贡献的动作时由客户端内核发起；`kind`/`file` 仅文件消息提供；返回 `{text?}` / `{handled?:true}`（超时 5 s） |
| `HostCardAction` | 请求 | `{action:string, messageId:string, conversationId:string, values?:object}` | 交互式卡片按钮/表单提交（见 §5 卡片小节）：用户在客户端点击卡片动作或提交表单时由客户端内核发给 `card.plugin` 指定的插件；返回 `{text?}` / `{handled?:true}`（超时 5 s） |
| `HostScheduleTick` | 请求 | `{id:string, name:string, payload?:any, count:int}` | **服务端（hub 内核）**：定时任务到点发给插件（超时 5 s）；进程外 SDK `host.schedule()` 的 handler 在此被调用，返回 `{}` |
| `HostCapabilityInvoke` | 请求 | `{capability:string, params?:object, caller:string}` | 插件间能力调用（见 §6.5）：提供者返回结果对象（超时 5 s） |
| `HostPing` | 请求 | `{}` | 健康检查，2 s 无响应记一次失联 |
| `HostShutdown` | 通知 | `{reason:string}` | 优雅退出请求，3 s 内未退出则 terminate |

### 1.3 管道返回值（`HostPipelineInvoke` 的 result）

```jsonc
{ "action": "pass" }                        // 不处理，交给下一个中间件
{ "action": "drop" }                        // 丢弃这条消息
{ "action": "replace", "message": {...} }   // 替换消息（必须含 id/conversationId/text）
```

### 1.4 实现状态（2026-12-14 审计；2026-12-21 更新）

契约与实现逐条核对结果：

| 方法 | 方向 | 状态 |
|---|---|---|
| `PluginHello` | →host | ✅ 内核校验 apiVersion 并回 `HostWelcome` |
| `HostLog` / `HostNotify` | →host | ✅ |
| `ConvList` / `ChatHistory` / `ChatSendAsUser` | →host | ✅ |
| `UiStatusbarSet` / `UiPanelUpdate` | →host | ✅ |
| `HostConfigGet/set` / `HostStorageGet/set` | →host | ✅ |
| `HostStop` | →host | ✅ |
| `HostWelcome` / `HostEvent` / `HostShutdown` | host→ | ✅ |
| `HostPipelineInvoke` | host→ | ✅（M4，单插件 80 ms 超时按 pass 放行） |
| **`HostPing`** | host→ | ✅（M5 起每 30 s 对 Ready 插件发一次，2 s 无响应记「失联」日志） |
| **`HostPanelPull`** | host→ | ✅ 已实现：右侧插件面板首次可见时内核发请求（params `{panelId}`；插件回 `{}` 后用 `UiPanelUpdate` 推数据） |
| **`HostUiAction`** | host→ | ✅ 已实现：`html` 面板内 `xpr://action/<actionId>` 链接或 `ChatComposerToolbar` 槽位按钮触发（2026-12-21 接入）；返回 `{insertText}` 时宿主插入消息输入框 |
| **`HostCommandInvoke`** | host→ | ✅ 已实现：输入框 `/` 触发命令补全，回车执行；未授权命令不列出，内核拒绝调用 |
| **`HostMessageAction`** | host→ | ✅ 已实现（客户端）：消息列表右键菜单列出 `contributes.messageActions`（已授权）；触发后 `Kernel::invokeMessageAction`，返回 `{text}` 则当普通消息发送（走 Outbound 管道） |
| **`HostCardAction`** | host→ | ✅ 已实现（客户端）：点击带 `card.actions` / `card.form` 的消息弹出交互对话框；选择动作/提交表单后 `Kernel::invokeCardAction` 发往 `card.plugin`；hub `host.send` 自动为 card 补 `plugin` 字段 |
| **`HostSchedule` / `HostUnschedule` / `HostScheduleTick`** | host→ | ✅ 已实现：仅服务端内核（hub/kernel）；进程内 `host.schedule(name, fn, intervalMs, opts)` 直接回调，进程外 SDK 同签名走 HostSchedule + HostScheduleTick；参数/上限校验，插件停用或激活失败自动清理 |
| **`HostCapabilityList` / `HostCapabilityCall`** | →host | ✅ 已实现：能力表按清单 `capabilities` 声明（同名先扫描到者生效）；调用需 `CapabilityCall` 权限且已被授予，宿主转发到提供者 `HostCapabilityInvoke`（5 s 超时） |
| **`HostCapabilityInvoke`** | host→ | ✅ 已实现：SDK `host.provide(name, handler)` 处理并回结果 |

未实现的方法请求会得到 `-32601`，插件应按「不支持」处理，不要重试。

### 1.5 错误码

| code | 含义 |
|---|---|
| `-32600` | 非法请求（不是合法 JSON-RPC 对象） |
| `-32601` | 方法不存在或不支持 |
| `-32602` | 参数错误（缺字段 / 类型不符） |
| `-32001` | 超时 |
| `-32003` | 权限不足（`data.required` 给出所需权限名） |
| `-32004` | 状态不允许（如未 Ready 就调 `ChatHistory`） |
| `-32005` | 资源不存在（会话 / 面板 / key） |

---

## 2. 事件表（host → plugin）

订阅方式：`plugin.json` 的 `subscriptions: ["ChatMessageInbound", ...]`。
**未订阅的主题不会发送**。payload 是白名单投影，不是协议 body 的直接透传（P1-4）。

| topic | payload 字段 | 发布状态 |
|---|---|---|
| `AppReady` | `{}` | ✅ 已发布（MainWindow 就绪；粘性，晚订阅的插件在握手后补收一次） |
| `ConnState` | `state` (string) | ✅ 已发布（MainWindow） |
| `AuthOk` | `user` `{id,name}` | ✅ 已发布（MainWindow） |
| `ConvCreated` | `conversation` `{id,kind,title,lastSeq}` | ✅ 已发布（MainWindow） |
| `ConvUpdated` | `conversation` 同上 + `unread` (int) | ✅ 已发布（MainWindow） |
| `ConvOpened` | `conversationId` (string) | ✅ 已发布（MainWindow，打开会话） |
| `PresenceChanged` | `users` `[{id,name,online}]` | ✅ 已发布（MainWindow） |
| `ChatMessageInbound` | `message` `{id,conversationId,senderId,senderName,text,seq,at,via?}` | ✅ 已发布（MainWindow） |
| `ChatMessageOutbound` | `message` 同上（`seq` 可能为 0） | ✅ 已发布（MainWindow） |
| `ChatMessageAcked` | `id` (string), `seq` (int) | ✅ 已发布（MainWindow，收到服务端 ack） |
| `FileUploaded` | `file` `{name,size,sha256}` | ❌ 已移除（2026-12-29；随文件传输外移，宿主不再发布） |
| `FileProgress` | `{kind:"upload"\|"download", sent?, received?, total}` | ❌ 已移除（2026-12-29；随文件传输外移，宿主不再发布；插件用 `UiStatusbarSet` 提示进度） |
| `ThemeChanged` | `mode` (`"light"`\|`"dark"`), `theme` (string：`"default"` 或 `"plugin:<pluginId>:<themeId>"`) | ✅ 已发布（MainWindow，主题切换/选择插件主题） |
| `PluginError` | `pluginId` (string), `code` (`failed`\|`crashed`), `message` (string) | ✅ 已发布（Kernel，插件 Failed/Crashed 时） |

> 12 个事件由宿主发布（`FileUploaded`/`FileProgress` 已于 2026-12-29 随文件传输外移移除）；未订阅的主题依旧不会发送；其中 `AppReady` 是粘性事件：之后才握手订阅的插件在订阅生效时补收一次最新值。

---

## 3. 槽位表（UI，v1 只开 6 个）

槽位名**一旦发布不可改名**（改名 = 破坏性变更）。新增槽位不算破坏。

| slot | 位置 | 允许的贡献 | 渲染器 |
|---|---|---|---|
| `MenuServices` | 顶部「服务」菜单 | 菜单项 | 原生菜单 |
| `MenuTray` | 托盘右键菜单 | 菜单项 | 原生菜单 |
| `TabsRight` | 右侧标签页 | 面板 | `html` / `kv` / `builtin.manager` / `log` |
| `StatusbarLeft` | 底部状态栏左 | 纯文本 | 原生标签 |
| `StatusbarRight` | 底部状态栏右 | 纯文本 | 原生标签 |
| `ChatComposerToolbar` | 输入框工具条 | 菜单项（`contributes.menus[] slot="ChatComposerToolbar"`；`label` 作按钮文字、`action` 作 HostUiAction 的 actionId） | 原生按钮（客户端已实现，2026-12-21）；点击发 `HostUiAction{slot:"ChatComposerToolbar", actionId, context:{conversationId}}`，返回 `{insertText}` 插入输入框 |

---

## 4. 权限表

### 4.0 授权模型

**清单只声明，用户才授予。** 判定链 fail-closed：

```
未注入 TrustStore        → 拒绝（-32003）
内容指纹 ≠ 用户确认时的  → 拒绝（-32003，「未被信任」）
授权列表不含该权限       → 拒绝（-32003，「未被授予」）
以上都通过               → 放行
```

`permissionsMode` 字段**已删除**：插件不能自选宽松模式，由内核统一强制。

受控方法：`HostNotify` / `ConvList` / `ChatHistory` / `ChatSendAsUser` / `HostStorageGet|set`。

### 4.1 权限清单

| 权限 | 说明 | 默认 |
|---|---|---|
| `FsReadPlugin` | 读自身插件目录 | **授予** |
| `FsReadAppdata` | 读 `%APPDATA%/TYChat/plugins/<id>/` | 授予 |
| `FsWriteAppdata` | 写上述目录 | 声明后授予 |
| `NetListen:<port>` | 监听端口，`*` 表示任意 | 需授权 |
| `NetConnect` | 主动外连 | 需授权 |
| `ChatRead` | 读会话与历史 | 需授权 |
| `ChatSendAsUser` | 以用户身份发消息 | **不授予**，见 4.2 |
| `Notify` | 桌面通知 | 需授权 |
| `ProcessSpawn` | 启动子进程 | 需授权 |
| `Clipboard` | 读写剪贴板 | 需授权 |
| `FileTransfer` | 文件传输：`host.file.*` 全部方法（含拿到文件服务 token） | 需授权；可读写服务端全部文件 |
| `CapabilityCall` | 调用其他插件提供的能力（`HostCapabilityCall`） | 需授权 |

> **强制范围说明（2026-12-16 对齐实现）**：内核只对经过 RPC 的受控方法做 fail-closed 拦截
> （`ChatRead` / `ChatSendAsUser` / `Notify` / `FsReadAppdata` / `FsWriteAppdata` 等，
> 未授权回 `-32003` + `data.required`）。`FsReadPlugin`、`NetListen`、`NetConnect`、
> `ProcessSpawn`、`Clipboard` **目前只作声明与知情提示**——插件是独立进程，内核无法阻止
> 它直接访问系统资源；确认框里已明确提示这一点。

### 4.2 `ChatSendAsUser` 安全约定

- 默认**不授予**：信任确认框与「授权管理…」里 `ChatSendAsUser` 默认不勾选，必须由用户显式勾选。
- **`via` 随消息跨端**：调用 `ChatSendAsUser` 时内核强制以插件清单 id 作为信封顶层 `via`（忽略插件入参，插件不能伪造）；`NetClient::sendMessage` 把 `via` 放进 `chat.send` 信封；Hub 校验格式（1–64 个 ASCII 字母数字 `._-`）后落库（`messages.via`），在 `chat.recv` / `sync.chunk` 回显；本地与其它客户端都显示「由 XX 插件代发」。`via` 是代发标注而非安全边界：普通客户端直接发协议帧时 Hub 无法证伪。
- 未授予时调用 → `-32003`，`data.required = "ChatSendAsUser"`（已实现）。

---

### 4.3 信任模型（M4.5）

用户第一次启用插件、或插件**内容**发生变化时，客户端会弹确认框，逐条列出权限的通俗说明。

确认后客户端记录**插件内容指纹**（`plugins/trusted/<id>`），而不是插件名：指纹对插件目录内除隐藏文件/目录（`.` 开头，如 `.git`、`.backups`）和根 `settings/`（插件运行期数据）之外的**全部文件（含代码/脚本）**的相对路径 + 内容计算 SHA-256，因此只替换可执行文件/脚本也会触发重新确认。

| 情形 | 行为 |
|---|---|
| 从未确认过 | 弹框，**逐项勾选权限**（除 `ChatSendAsUser` 默认不勾选外其余默认勾选），按钮「信任并启动 / 取消」 |
| 内容指纹一致 | 直接启动 |
| 内容指纹不一致（升级、改权限、代码/脚本被改） | 弹框并醒目提示「插件文件与上次确认时不一致」，需重新逐项确认（**默认全部不勾选**，避免悄悄扩大授权） |
| 用户取消 | 不启动，面板提示「已取消启动：插件未被信任」 |
| 修改/撤销授权 | 插件面板「授权管理…」可逐项改授权（按钮「保存授权」）；「撤销信任」清空记录，下次启动重新确认 |

确认框还会显示内容指纹的前 16 位，便于用户人工比对。

## 5. 数据结构（插件可见字段白名单）

> 只有下表字段对插件可见。协议新增字段**不会**自动出现在插件侧，必须由投影层显式加入。

**conversation**

```jsonc
{ "id": "group:dev", "kind": "group|dm", "title": "研发部", "lastSeq": 128, "unread": 2 }
```

**message**

```jsonc
{ "id": "0190...", "conversationId": "group:dev", "senderId": "u_1",
  "senderName": "张三", "text": "hi", "seq": 128, "at": 1700000000000, "via": "hub" }
```

**只读消息卡片（`body.card`，P2 §4.1 最小版；v1 兼容新增）**

`kind = "text"` 的消息体可带一个可选 `card` 对象，用于展示**只读卡片**（无按钮、无表单、无交互）：

```jsonc
{ "kind": "text", "text": "卡片说明", 
  "card": { "title": "构建结果", "body": "全部通过", 
            "fields": [ { "label": "耗时", "value": "3.2s" }, { "label": "状态", "value": "成功" } ] } }
```

| 字段 | 上限 | 说明 |
|---|---|---|
| `title` | ≤ 120 字符 | 卡片标题（可选） |
| `body` | ≤ 4000 字符 | 卡片正文（可选，纯文本，可含换行） |
| `fields` | ≤ 20 项 | 键值列表（可选）；每项 `label` ≤ 40 字符、`value` ≤ 200 字符 |

约束：纯文本；发送方/宿主不对 `card` 做交互语义；读取方（客户端）渲染时按上表截断/丢弃非法项。未知 `card` 字段忽略。
服务端插件通过 `host.send(channelId, text, { title, body, fields })`（第三参即 card）发送；`sendTo`/`broadcast` 的 `env.body.card` 原样保留。
卡片只是消息 `body` 的一个可选字段：`hub` 的 `store`/`validateEnvelope` 无需新列（body 以 JSON 存取/转发）；客户端把消息 `card` 存到 `Message::card` 并以只读文本块渲染（`MessageModel` `CardRole` 已暴露原始对象，后续可替换为卡片气泡样式）。

**交互式卡片（`body.card.actions` / `body.card.form`，P2 §4.1；v1 兼容新增字段）**

`card` 在只读字段之外可带交互声明：

```jsonc
"card": {
  "title": "审批请求", "body": "请确认发布 v1.2",
  "plugin": "myapi",                       // 处理交互的插件 id；host.send 会自动补成发送方插件 id
  "actions": [ { "id": "approve", "label": "批准" }, { "id": "reject", "label": "拒绝" } ],
  "form": {
    "fields": [
      { "name": "reason", "label": "原因", "type": "text", "required": false, "placeholder": "可选" },
      { "name": "env", "label": "环境", "type": "select", "options": [ { "value": "prod", "label": "生产" } ] },
      { "name": "force", "label": "强制", "type": "checkbox" }
    ],
    "submitLabel": "提交", "submitAction": "submit"
  }
}
```

| 字段 | 上限 | 说明 |
|---|---|---|
| `plugin` | 插件 id（≤64） | 处理该卡片动作的插件；服务端插件 `host.send` 未指定时由 hub 自动填成发送方 id；`sendTo`/`broadcast` 需插件自行在 card 里填写 |
| `actions` | ≤ 6 项；`id` ≤ 32（`[A-Za-z0-9._-]+`）、`label` ≤ 24 | 卡片按钮（只读卡片画成带框块里的 `[label]` 文本） |
| `form` | ≤ 8 个字段；`fields[].name` ≤ 32（`[A-Za-z0-9_.-]+`）、`label` ≤ 40、`type` ∈ `text`/`textarea`/`checkbox`/`select`；`select.options` ≤ 20（`value` ≤ 64、`label` ≤ 40）；`placeholder` ≤ 60 | 表单字段；`required` 为真时空值不允许提交 |
| `form.submitLabel` / `submitAction` | ≤ 24 / ≤ 32（缺省 `submit`） | 表单提交按钮文字与动作 id |

- 交互流程：客户端在带 `actions`/`form` 的消息上响应点击（弹出交互对话框：按钮 + 表单字段；`select` 下拉、`checkbox` 勾选、`textarea` 多行）→
  用户点击动作或提交表单 → 内核向 `card.plugin` 发 `HostCardAction {action, messageId, conversationId, values?}`（超时 5 s；`values` 只在表单提交/带表单时提供，按字段 `name` 取值）。
- 插件返回 `{text}` → 客户端把 text 当普通消息发送（走 Outbound 管道）；`{handled:true}` → 视为已处理；`{}`/`{handled:false}` → 无操作（插件也可在处理器里改用 `host.send` 发新消息/更新卡片）。
- 宿主不替插件做任何授权判断（用户主动点击即视为同意发起调用）；插件未运行/未就绪时客户端提示失败。
- - 普通用户发只读卡片（2026-12-21 补）：客户端输入区「卡片」按钮可创作并发送只读卡片（`title` + 最多 3 个 `fields`；正文作为消息 `text`；不带 `actions`/`form`，因此不需要 `card.plugin`）；发送仍走 Outbound 管道（只改写文本、卡片保留）→ Hub 保留 `body.card` → 各端渲染。带按钮/表单的交互卡片仍由插件（服务端 `host.send` 或客户端插件 `ChatSendAsUser`）发起。
- 客户端插件发卡片（2026-12-21 补）：`ChatSendAsUser` params 可带可选 `card` 对象（非对象 → `-32602`）；客户端内核**强制** `card.plugin = 发起插件 id`（忽略入参）；Hub 落库/转发 `body.card`（须为对象且 ≤16 KiB，否则 `BAD_FRAME`/`PAYLOAD_TOO_LARGE`）。服务端 `host.sendTo`/`host.broadcast` 的 `env.body.card` 未填 `plugin` 时内核同样自动补发送方 id。注意：客户端插件发出的卡片只有安装了该插件的端能交互（其它端点击会提示插件未运行/未响应）；普通用户目前没有创作卡片的消息输入 UI（仍只能由插件发起）。
- 客户端本地已处理状态（2026-12-21 补）：用户成功触发某个 `actions[].id` / 提交表单（`form.submitAction`）后，客户端在原消息卡片块上回填标记（`[✓ label]`、`表单：…（✓ 已提交）`），再次点击不显示已处理的动作；状态仅在本地当前会话内（内存，不持久化、不跨端）。

**消息渲染装饰（`body.decor`，P2 §4.2；v1 兼容新增，纯文本/只读）**

`kind = "text"` 的消息体还可带可选 `decor` 对象，由插件提供渲染提示（客户端不自动联网抓取）：

```jsonc
"decor": {
  "badges": [ { "text": "已翻译" }, { "text": "重要" } ],
  "fold":   { "title": "展开详情", "text": "默认折叠的细节文本" },
  "linkPreview": { "url": "https://example.com/a", "title": "示例链接", "description": "链接说明" }
}
```

| 字段 | 上限 | 说明 |
|---|---|---|
| `badges` | ≤ 4 项；每项 `text` ≤ 24 字符（或直接字符串） | 消息角标（客户端显示在消息元信息里，如 `[已翻译]`） |
| `fold` | `title` ≤ 80、`text` ≤ 4000 | 折叠块（客户端**已实现点击展开/收起**，2026-12-21：折叠态显示 `▸ 标题（点击展开）`，展开态显示 `▾ 标题（点击收起）` + `│ 行` 正文；点击带 `decor.fold` 的消息即切换，按消息 id 记忆状态） |
| `linkPreview` | `url` ≤ 500、`title` ≤ 120、`description` ≤ 300 | 链接预览文字（插件提供的信息，**宿主不自动抓取 URL**）；客户端点击带此预览的消息会在系统浏览器打开 `http`/`https` URL（其它协议忽略；若消息同时有 `actions`/`form`/`fold`，点击优先给卡片交互或折叠切换） |

服务端插件：`host.send(channelId, text, card, decor)`（第四参为 decor；服务端 SDK `host.send(channelId, text, { card, decor })`）。`sendTo`/`broadcast` 的 `env.body.decor` 原样保留。客户端把 `body.decor` 存到 `Message::decor`，`MessageModel` 以 `DecorRole` 暴露原始对象，并渲染为 `MetaRole` 的角标 + `TextRole` 末尾的只读文本块（按上表截断）。

---

## 6. 面板契约

### 6.1 静态声明

```jsonc
"contributes": {
  "panels": [{ "id": "hub.panel", "slot": "TabsRight", "title": "服务端",
               "renderer": "html", "file": "panel.html" }]
}
```

`renderer: "kv"` 不需要 `file`；`builtin.manager` 由内核注册。

### 6.2 动态更新（`UiPanelUpdate`）

```jsonc
// kind = "html"：整段 HTML，主程序用 QTextBrowser 渲染（无 JS）
{ "panelId": "hub.panel", "kind": "html", "html": "<b>运行中</b>" }

// kind = "kv"：只有键值行，主程序渲染成表格
{ "panelId": "hub.panel", "kind": "kv",
  "rows": [ { "label": "监听端口", "value": "8418", "level": "info" },
            { "label": "连接数",   "value": "3",    "level": "ok"   } ] }
```

`level` ∈ `info` / `ok` / `warn` / `error`。

**推送时机**：面板首次可见时内核发 `HostPanelPull`，插件再回 `UiPanelUpdate`。
**禁止**在 `Ready` 阶段主动推——N 个插件同时推 HTML 会让启动肉眼可见地卡。

**UI 动作**：`html` 面板里的链接若为 `xpr://action/<actionId>`，宿主把它转为
`HostUiAction { slot: "TabsRight", actionId, context: {} }` 发给插件；插件返回 `{ insertText }` 时宿主把文本插入消息输入框。

---

### 6.3 配置 schema 与自动设置页（`contributes.configuration`）

清单可声明 `contributes.configuration.fields[]`，宿主在插件管理面板的「设置…」里据此自动生成表单（读写仍走 `HostConfigGet/Set`，存储在 `QSettings` 的 `plugins/<id>/<key>`）：

```jsonc
"contributes": {
  "configuration": {
    "fields": [
      { "key": "apiKey", "type": "string", "title": "API Key", "description": "...", "secret": true },
      { "key": "mode", "type": "enum", "title": "模式", "options": ["fast", "safe"], "default": "fast" },
      { "key": "limit", "type": "int", "default": 10 },
      { "key": "enabled", "type": "bool", "default": true }
    ]
  }
}
```

- `key` 规则同 `HostConfigGet/Set`：1–128 个 ASCII 字母/数字/`._-:`，同一清单内不得重复（否则后者被忽略）。
- `type`：`string`（单行）、`text`（多行）、`int`、`bool`、`enum`（需 `options`）；未知类型按 `string` 处理。
- `secret: true`：宿主用 Windows DPAPI（`CryptProtectData`，当前用户作用域）加密后写入 QSettings（形如 `dpapi:<base64>`）；`HostConfigGet` 读回时解密为明文交给插件。**宿主的确认框、日志与设置页不得显示明文**；非 Windows 平台暂按明文存储（仅开发用）。
- `default`：用户尚未设置时的默认值。
- 服务端插件（`server-plugin.json`）同样支持 `contributes.configuration`（字段规则一致）：`host.config.set` 校验类型/枚举，`host.config.get` 在未设置且声明 `default` 时返回默认值，`host.config.template()` 生成配置模板；服务端配置写入本机 `ServerExPlugin/.config/<id>.json`（明文，管理员本机目录，不做 DPAPI）。

### 6.4 斜杠命令（`contributes.commands`）

清单可声明用户可在输入框直接输入的 `/<name>` 命令；宿主负责补全与解析，经 `HostCommandInvoke` 调用插件：

```jsonc
"contributes": {
  "commands": [
    { "name": "ping", "description": "测试插件存活", "argsHint": "[text]" },
    { "name": "kick", "description": "管理操作", "permission": "ChatSendAsUser" }
  ]
}
```

- `name`：`[a-z][a-z0-9_-]{0,31}`（不含 `/`），跨插件全局唯一；重名时扫描顺序先者生效。
- `description` / `argsHint`：仅补全列表展示（截断 120 / 40 字符）。
- `permission`：可选；声明后只有插件**已信任且该权限被授予**时命令才出现在补全列表；调用时内核再次校验（未授权不向插件发请求）。
- 交互：输入以 `/` 开头且尚未输入空格时弹出补全（按前缀过滤）；↑/↓ 选择，Tab 或回车补全为 `/name `，Esc 关闭。回车发送时宿主解析 `/name args`：
  - 命中命令 → 发 `HostCommandInvoke {command, args, conversationId?}`；插件返回 `{text}` → 宿主把 text 当普通消息（走 Outbound 管道）发送；返回 `{handled:true}`（无 text）→ 视为已处理，清空输入框；返回 `{}` / `{handled:false}` → 宿主把原文本当普通消息发送（兼容旧做法：用 Outbound 管道拦截 `/ping`）。
  - 未命中任何已注册命令的 `/xxx` → 照旧按普通消息发送。
  - 超时 5 s；插件未就绪时宿主提示失败、不发送。
- SDK：`host.onCommand(name, (params) => ({ text } | { handled: true }))`。

### 6.5 插件间能力调用（`capabilities` + `HostCapability*`）

插件在清单的 `capabilities`（或 `contributes.capabilities`）里声明自己提供的能力名，运行时用 SDK `host.provide(name, handler)` 注册处理函数：

```jsonc
// 提供者 plugin.json
{ "capabilities": ["greet"] }
```
```js
// 提供者插件：handler(params, meta) 可返回对象或 Promise<对象>；meta.caller 是调用方插件 id
host.provide('greet', (params) => ({ text: `hi ${params.name}` }));
```

- **能力名全局唯一**：只认清单**显式声明**的 `capabilities`（顶层或 `contributes.capabilities`；老 `type` 自动派生的 `ServiceServer/tool/builtin` 不算可调用能力）；扫描顺序先声明者生效，后到的同名声明被忽略（冲突拒绝注册）；`HostCapabilityList` 只列出生效能力。
- **调用方权限**：清单 `permissions` 须声明 `CapabilityCall` 且被用户授予（见 §4.1），否则 `HostCapabilityCall` 返回 `-32003` + `data.required = "CapabilityCall"`。
- 调用：`await host.callCapability('greet', { name: 'A' })` → 宿主向提供者发 `HostCapabilityInvoke { capability, params?, caller }`；提供者返回的对象作为结果。
- 错误：能力不存在 / 提供者未 Ready → `-32005`；提供者超时或失败 → `-32001`（5 s）；调用自己的能力 → `-32004`（重入保护：禁止自调用；链式调用受 5 s 超时约束）。
- 提供能力本身不需要权限（管理员信任模型）。

### 6.6 消息右键动作（`contributes.messageActions`）

清单 `contributes.messageActions[]` 声明消息上的右键动作：

```json
"contributes": {
  "messageActions": [
    { "id": "translate", "title": "翻译", "permission": "Notify" }
  ]
}
```

- `id`：`[a-z][a-z0-9_-]{0,31}`；跨插件同名 id 时扫描顺序先者生效（冲突后到者忽略）；非法/重复（同插件内）跳过。
- `title`：菜单里显示的文字（≤60；缺省用 id）。
- `permission`：可选；声明后只有插件已信任且该权限被授予时动作才出现在右键菜单，调用时内核再次校验（未授权不发请求）。
- 右侧列表（`MessageModel` 的快照）→ 菜单项 `title`；点击后内核发
  `HostMessageAction {action:id, message:{id, sender, text, replyTo?, via?, seq?, ts?, kind?, file?}}`（超时 5 s；文件消息时 `kind:"file"` 并附带 `file:{id,name,size,mime?,sha256?}`）。
- 插件返回 `{text}` → 宿主把 text 当普通消息发送（仍走 Outbound 管道）；返回 `{handled:true}`（无 text）→ 视为已处理；`{}`/`{handled:false}` → 无操作。
- 实现：客户端 `Manifest` 解析 + `Kernel::messageActions()/invokeMessageAction()` + `MainWindow` 消息视图右键菜单；服务端内核不使用该扩展点（清单中忽略）。

### 6.7 主题贡献（`contributes.themes`）

插件可在清单里声明配色主题（纯数据，无代码执行）：

```jsonc
"contributes": {
  "themes": [
    { "id": "night", "name": "夜空", "base": "light",
      "colors": { "windowBg": "#112233", "accent": "#445566" } }
  ]
}
```

| 字段 | 上限/规则 | 说明 |
|---|---|---|
| `id` | `[a-z][a-z0-9_-]{0,31}`；同插件内重名跳过 | 主题标识；客户端菜单 key 为 `plugin:<pluginId>:<themeId>` |
| `name` | ≤ 40 字符，缺省用 `id` | 菜单显示名 |
| `base` | `light` / `dark`（缺省 `dark`） | 基底（深/浅内置色板）；`colors` 覆盖在其上 |
| `colors` | 对象；键仅认 19 个主题字段；值必须 `#rrggbb`（否则忽略该字段）；空对象 → 该主题被丢弃；每插件最多 8 个主题 | 颜色覆盖：`windowBg panelBg inputBg text textDim border accent selectionBg selectionText buttonBg buttonHover bubbleMine bubbleMineText bubbleOther bubbleOtherText danger online offline avatarText` |

- 客户端扫描到合法清单即把主题列入「主题」菜单（不要求插件已激活/已信任——只影响配色，不涉及权限调用）；选中立即生效并持久化到 `QSettings`（`ui/themeKey`）；
  选中的主题被移除（插件被删/清单变化）时回退默认（跟随系统）。
- `ThemeChanged` 事件 payload 在原有 `mode`（`"light"`/`"dark"`，实际生效的深浅）之外新增 `theme`（`"default"` 或 `"plugin:<pluginId>:<themeId>"`），字段为兼容新增。


## 7. 示例插件骨架（Node，零依赖）

> 下面是最小骨架。**实际开发建议直接用 SDK**：`sdk/node/xpr.cjs` 封装了握手、事件、
> RPC、超时与回包，插件作者不用碰管道与帧（详见 `sdk/node/README.md`）。
> 裸协议写法的价值是「协议只有这些，没有魔法」。

```jsonc
// ExPlugin/PingPong/plugin.json
{
  "apiVersion": 1,
  "id": "PingPong",
  "name": "乒乓",
  "version": "1.0.0",
  "runtime": { "type": "process", "entry": "node.exe", "args": ["main.js", "--host-bridge"], "stdio": "rpc" },
  "permissions": ["ChatRead", "ChatSendAsUser"],
  "subscriptions": ["ChatMessageInbound"]
}
```

```js
// ExPlugin/PingPong/main.cjs —— 只依赖 node 内置模块
const readline = require('node:readline');

const send = (obj) => process.stdout.write(JSON.stringify(obj) + '\n');
const rl = readline.createInterface({ input: process.stdin });

rl.on('line', (line) => {
  let msg;
  try { msg = JSON.parse(line); } catch { return; }
  if (msg.method === 'HostWelcome') return;

  if (msg.method === 'HostEvent' && msg.params.topic === 'ChatMessageInbound') {
    const m = msg.params.payload.message;
    if (m.text === '!ping') {
      send({ jsonrpc: '2.0', id: 'r1', method: 'ChatSendAsUser',
             params: { conversationId: m.conversationId, text: 'pong' } });
    }
  }
  if (msg.id && msg.method === 'HostPing') {
    send({ jsonrpc: '2.0', id: msg.id, result: {} });
  }
});

send({ jsonrpc: '2.0', id: 'hello', method: 'PluginHello',
       params: { apiVersion: 1, pluginVersion: '1.0.0' } });
```

---

## 8. JavaScript SDK

`sdk/node/xpr.cjs` 是零依赖单文件 SDK，提供与 C++ 插件等价的能力，但不依赖 ABI：

```js
const { connect } = require('./xpr.cjs');
const host = connect();                       // 自动握手

host.on('ChatMessageInbound', (p) => {      // 订阅（需清单声明）
  if (p.message.text === '!ping') host.chat.send(p.message.conversationId, 'pong');
});
```

| SDK 调用 | 对应方法 |
|---|---|
| `host.chat.send` / `.history` | `ChatSendAsUser` / `ChatHistory` |
| `host.conv.list` | `ConvList` |
| `host.notify` | `HostNotify` |
| `host.ui.statusbar` / `.panel` | `UiStatusbarSet` / `UiPanelUpdate` |
| `host.config.*` / `host.store.*` | `host.config.*` / `host.storage.*` |
| `host.log.*` / `host.trace` | `HostLog` / 只写 stderr |
| `host.request` | 任意方法的底层出口 |

**脚本必须是 `.cjs`**：项目根 `package.json` 声明了 `"type": "module"`，`.js` 会被当 ESM。

---

## 9. 版本与兼容

| 规则 | 说明 |
|---|---|
| 插件声明 | `apiVersion` 整数；缺失按 1 处理并标记 legacy（无 RPC 通道） |
| 内核拒绝 | `apiVersion > XPR_API_VERSION` → 拒绝并提示升级客户端 |
| v1 内兼容 | 只允许**新增**方法、事件、槽位、权限 |
| 破坏性变更 | 改名 / 删除 / 改语义 → 递增 `XPR_API_VERSION`，至少保留一个大版本的兼容层 |
| legacy 插件 | 不握手 → `Legacy` 状态：进程可用、无 RPC、无事件、无管道 |

---

## 10. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| v1 | 2026-12-14 | 首次冻结：13 个事件、6 个槽位、10 个权限、16 个 RPC 方法、7 个错误码 |
| v1（M2 实现） | 2026-12-14 | 内核侧已实现 1.1 节的 12 个方法；`UiPanelUpdate` 目前只暂存数据（渲染在 M3）；权限只记录不拦截（M4 强制） |
| v1（M3 实现） | 2026-12-14 | 面板改为渲染器查表：`html` / `kv` / `builtin.manager`；`UiPanelUpdate` 已真正渲染到 kv 面板；未注册渲染器显示占位提示 |
| v1（M6 SDK） | 2026-12-14 | 新增 `sdk/node/xpr.cjs`，JS 插件可直接用 `host.chat.send` 等语义化调用；脚本须为 `.cjs` |
