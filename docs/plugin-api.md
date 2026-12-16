# XPR 插件 API 契约 v1（已冻结）

> 状态：**FROZEN · apiVersion = 1**（2026-12-14）
> 代码中的常量唯一出处：`shared/plugin-api.h`。本文件与它逐字对应，任何不一致都算 bug。
> 变更规则：改名 / 删除 / 语义变化 → 必须递增 `XPR_API_VERSION`；**新增**方法或事件可在 v1 内兼容发布。

---

## 0. 契约总览

```
主程序（内核 XPR）
   │  ① 静态声明   plugin.json 的 contributes / permissions / subscriptions
   │  ② 单向通知   host → plugin：host.event / host.welcome / host.shutdown / host.ping
   │  ③ 请求响应   plugin → host：host.log / chat.sendAsUser / ui.panel.update …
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
| 事件 `host.event` | **异步投递**，不等回包 | 主线程只入队，< 1 ms | 队列积压丢最旧 + 记 `plugin.error` |
| 管道 `host.pipeline.invoke` | **同步**（按优先级串行） | 单插件 80 ms（`kPipelinePluginTimeoutMs`）＋调用方总预算（outbound 120 ms） | 超时按 `pass` 放行；**无熔断计数**（未实现）；并发请求进入上限 4 的 FIFO 队列，满则立即回 `busy=true` 明确拒绝 |
| 请求 `plugin → host` | 异步，带超时 | 默认 10 s | 超时回 `-32001` |

> **红线：任何在内核主线程上等待插件回包的代码路径都是 bug。**

---

## 1. 方法表（RPC）

### 1.1 plugin → host（插件发起）

| 方法 | 权限 | params | result | 说明 |
|---|---|---|---|---|
| `plugin.hello` | — | `{apiVersion:int, pluginVersion:string}` | `host.welcome` 由内核回发 | **握手唯一入口**，必须在进程启动后 5 s 内发出 |
| `host.log` | — | `{level:"debug"\|"info"\|"warn"\|"error", message:string}` | `{}` | 写入内核日志 |
| `host.notify` | `notify` | `{title:string, body:string}` | `{}` | 桌面通知 |
| `conv.list` | `chat.read` | `{}` | `{conversations:[...]}` | 会话列表，字段见 §5 |
| `chat.history` | `chat.read` | `{conversationId:string, before?:int, limit?:int}` | `{messages:[...]}` | 历史消息 |
| `chat.sendAsUser` | `chat.sendAsUser` | `{conversationId:string, text:string}` | `{id:string, seq:int}` | **代用户发消息**：默认不授予，见 §4.2 |
| `ui.statusbar.set` | — | `{slot:"statusbar.left"\|"statusbar.right", text:string, ttlMs?:int}` | `{}` | 状态栏文本 |
| `ui.panel.update` | — | `{panelId:string, kind:"html"\|"kv", ...}` | `{}` | 刷新自己的面板，schema 见 §6.2 |
| `host.config.get` | — | `{key:string}` | `{value:any}` | 插件私有配置（`QSettings: plugins/<id>/`） |
| `host.config.set` | — | `{key:string, value:any}` | `{}` | 写插件私有配置 |
| `host.storage.get` | `fs.read:appdata` | `{key:string}` | `{value:any}` | 私有 KV 存储 |
| `host.storage.set` | `fs.write:appdata` | `{key:string, value:any}` | `{}` | 私有 KV 存储 |
| `host.stop` | — | `{}` | `{}` | 请求内核停止自己（优雅退出） |
| `host.file.service` | `file.transfer` | `{}` | `{host,port,token,maxSize}` 或 `{}` | 文件服务会话参数（契约见 [file-transfer-contract.md](file-transfer-contract.md)） |
| `host.file.pickOpen` | `file.transfer` | `{}` | `{path}` 或 `{cancelled:true}` | 宿主弹选择文件对话框 |
| `host.file.pickSave` | `file.transfer` | `{suggestedName?}` | `{path}` 或 `{cancelled:true}` | 宿主弹保存文件对话框 |
| `host.file.sendAsMessage` | `file.transfer` | `{conversationId, file}` | `{id}` | 发送 `kind=file` 文件消息 |
| `host.file.upload` | `file.transfer` | `{path}` | `{ok:true, meta}` / 错误 | 宿主代理上传（内置 `FileClient` 完成，进度走 `file.progress`） |
| `host.file.download` | `file.transfer` | `{fileId, savePath}` | `{ok:true, savePath}` / 错误 | 宿主代理下载（内置 `FileClient` 完成） |

### 1.2 host → plugin（内核发起）

| 方法 | 类型 | params | 说明 |
|---|---|---|---|
| `host.welcome` | 通知 | `{apiVersion:int, pluginId:string, permissions:[string], capabilities:[string], slots:[string]}` | 握手成功回执；收到后插件可开始发请求 |
| `host.event` | 通知 | `{topic:string, payload:object, ts:int}` | 订阅事件推送，payload 见 §2 |
| `host.pipeline.invoke` | **请求** | `{stage:"inbound"\|"outbound", message:object}` | 管道中间件；单插件超时 80 ms（超出按 pass 放行） |
| `host.ui.action` | 请求 | `{slot:string, actionId:string, context?:object}` | 用户点了插件贡献的按钮；返回 `{}` 或 `{insertText:string}` |
| `host.ping` | 请求 | `{}` | 健康检查，2 s 无响应记一次失联 |
| `host.shutdown` | 通知 | `{reason:string}` | 优雅退出请求，3 s 内未退出则 terminate |

### 1.3 管道返回值（`host.pipeline.invoke` 的 result）

```jsonc
{ "action": "pass" }                        // 不处理，交给下一个中间件
{ "action": "drop" }                        // 丢弃这条消息
{ "action": "replace", "message": {...} }   // 替换消息（必须含 id/conversationId/text）
```

### 1.4 实现状态（2026-12-14 审计）

契约与实现逐条核对结果：

| 方法 | 方向 | 状态 |
|---|---|---|
| `plugin.hello` | →host | ✅ 内核校验 apiVersion 并回 `host.welcome` |
| `host.log` / `host.notify` | →host | ✅ |
| `conv.list` / `chat.history` / `chat.sendAsUser` | →host | ✅ |
| `ui.statusbar.set` / `ui.panel.update` | →host | ✅ |
| `host.config.get/set` / `host.storage.get/set` | →host | ✅ |
| `host.stop` | →host | ✅ |
| `host.welcome` / `host.event` / `host.shutdown` | host→ | ✅ |
| `host.pipeline.invoke` | host→ | ✅（M4，单插件 80 ms 超时按 pass 放行） |
| **`host.ping`** | host→ | ✅（M5 起每 30 s 对 Ready 插件发一次，2 s 无响应记「失联」日志） |
| **`host.panel.pull`** | host→ | ❌ **未实现**：面板首次可见时主动拉数据，留 M3.5 |
| **`host.ui.action`** | host→ | ❌ **未实现**：`chat.composer.toolbar` 槽位未接入，留 M3.5 |

未实现的方法请求会得到 `-32601`，插件应按「不支持」处理，不要重试。

### 1.5 错误码

| code | 含义 |
|---|---|
| `-32600` | 非法请求（不是合法 JSON-RPC 对象） |
| `-32601` | 方法不存在或不支持 |
| `-32602` | 参数错误（缺字段 / 类型不符） |
| `-32001` | 超时 |
| `-32003` | 权限不足（`data.required` 给出所需权限名） |
| `-32004` | 状态不允许（如未 Ready 就调 `chat.history`） |
| `-32005` | 资源不存在（会话 / 面板 / key） |

---

## 2. 事件表（host → plugin）

订阅方式：`plugin.json` 的 `subscriptions: ["chat.message.inbound", ...]`。
**未订阅的主题不会发送**。payload 是白名单投影，不是协议 body 的直接透传（P1-4）。

| topic | payload 字段 | 发布状态 |
|---|---|---|
| `app.ready` | `{}` | ❌ 未实现（内核无发布点） |
| `conn.state` | `state` (string) | ✅ 已发布（MainWindow） |
| `auth.ok` | `user` `{id,name}` | ✅ 已发布（MainWindow） |
| `conv.created` | `conversation` `{id,kind,title,lastSeq}` | ✅ 已发布（MainWindow） |
| `conv.updated` | `conversation` 同上 + `unread` (int) | ✅ 已发布（MainWindow） |
| `conv.opened` | `conversationId` (string) | ❌ 未实现（内核无发布点） |
| `presence.changed` | `users` `[{id,name,online}]` | ✅ 已发布（MainWindow） |
| `chat.message.inbound` | `message` `{id,conversationId,senderId,senderName,text,seq,at,via?}` | ✅ 已发布（MainWindow） |
| `chat.message.outbound` | `message` 同上（`seq` 可能为 0） | ✅ 已发布（MainWindow） |
| `chat.message.acked` | `id` (string), `seq` (int) | ❌ 未实现（内核无发布点） |
| `file.uploaded` | `file` `{name,size,sha256}` | ❌ 未实现（内核无发布点） |
| `file.progress` | `{kind:"upload"\|"download", sent?, received?, total}` | ✅ 已发布（MainWindow，文件传输进度） |
| `theme.changed` | `mode` (`"light"`\|`"dark"`) | ❌ 未实现（内核无发布点） |
| `plugin.error` | `pluginId` (string), `code` (`failed`\|`crashed`), `message` (string) | ✅ 已发布（Kernel，插件 Failed/Crashed 时） |

> 标注 ❌ 的主题可以写进 `subscriptions`，但目前永远不会收到事件。

---

## 3. 槽位表（UI，v1 只开 6 个）

槽位名**一旦发布不可改名**（改名 = 破坏性变更）。新增槽位不算破坏。

| slot | 位置 | 允许的贡献 | 渲染器 |
|---|---|---|---|
| `menu.services` | 顶部「服务」菜单 | 菜单项 | 原生菜单 |
| `menu.tray` | 托盘右键菜单 | 菜单项 | 原生菜单 |
| `tabs.right` | 右侧标签页 | 面板 | `html` / `kv` / `builtin.manager` / `log` |
| `statusbar.left` | 底部状态栏左 | 纯文本 | 原生标签 |
| `statusbar.right` | 底部状态栏右 | 纯文本 | 原生标签 |
| `chat.composer.toolbar` | 输入框工具条 | 按钮 | 原生按钮 |

---

## 4. 权限表

### 4.0 授权模型

**清单只声明，用户才授予。** 判定链 fail-closed：

```
未注入 TrustStore        → 拒绝（-32003）
清单哈希 ≠ 用户确认时的  → 拒绝（-32003，「未被信任」）
授权列表不含该权限       → 拒绝（-32003，「未被授予」）
以上都通过               → 放行
```

`permissionsMode` 字段**已删除**：插件不能自选宽松模式，由内核统一强制。

受控方法：`host.notify` / `conv.list` / `chat.history` / `chat.sendAsUser` / `host.storage.get|set`。

### 4.1 权限清单

| 权限 | 说明 | 默认 |
|---|---|---|
| `fs.read:plugin` | 读自身插件目录 | **授予** |
| `fs.read:appdata` | 读 `%APPDATA%/TYChat/plugins/<id>/` | 授予 |
| `fs.write:appdata` | 写上述目录 | 声明后授予 |
| `net.listen:<port>` | 监听端口，`*` 表示任意 | 需授权 |
| `net.connect` | 主动外连 | 需授权 |
| `chat.read` | 读会话与历史 | 需授权 |
| `chat.sendAsUser` | 以用户身份发消息 | **不授予**，见 4.2 |
| `notify` | 桌面通知 | 需授权 |
| `process.spawn` | 启动子进程 | 需授权 |
| `clipboard` | 读写剪贴板 | 需授权 |
| `file.transfer` | 文件传输：`host.file.*` 全部方法（含拿到文件服务 token） | 需授权；可读写服务端全部文件 |

> **强制范围说明（2026-12-16 对齐实现）**：内核只对经过 RPC 的受控方法做 fail-closed 拦截
> （`chat.read` / `chat.sendAsUser` / `notify` / `fs.read:appdata` / `fs.write:appdata` 等，
> 未授权回 `-32003` + `data.required`）。`fs.read:plugin`、`net.listen`、`net.connect`、
> `process.spawn`、`clipboard` **目前只作声明与知情提示**——插件是独立进程，内核无法阻止
> 它直接访问系统资源；确认框里已明确提示这一点。

### 4.2 `chat.sendAsUser` 安全约定

- 默认**不授予**：信任确认框与「授权管理…」里 `chat.sendAsUser` 默认不勾选，必须由用户显式勾选。
- **`via` 标记目前仅在客户端本地视图**：`HostCallbacks::sendMessage` 给本地消息渲染「由 XX 插件代发」角标；网络消息不携带 `via`，Hub 也不落库（跨端 `via` 字段与 Hub 落库**尚未实现，规划**）。
- 未授予时调用 → `-32003`，`data.required = "chat.sendAsUser"`（已实现）。

---

### 4.3 信任模型（M4.5）

用户第一次启用插件、或插件清单发生变化时，客户端会弹确认框，逐条列出权限的通俗说明。

确认后客户端记录**清单哈希**（`plugins/trusted/<id>`），而不是插件名：

| 情形 | 行为 |
|---|---|
| 从未确认过 | 弹框，**逐项勾选权限**（`chat.sendAsUser` 默认不勾选），按钮「信任并启动 / 取消」 |
| 哈希一致 | 直接启动 |
| 哈希不一致（升级、改权限、被改动） | 弹框并醒目提示「清单与上次确认时不一致」，需重新核对（已信任的按原授权预勾选） |
| 用户取消 | 不启动，面板提示「已取消启动：插件未被信任」 |
| 修改/撤销授权 | 插件面板「授权管理…」可逐项改授权；「撤销信任」清空记录，下次启动重新确认 |

确认框还会显示清单指纹的前 16 位，便于用户人工比对。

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

---

## 6. 面板契约

### 6.1 静态声明

```jsonc
"contributes": {
  "panels": [{ "id": "hub.panel", "slot": "tabs.right", "title": "服务端",
               "renderer": "html", "file": "panel.html" }]
}
```

`renderer: "kv"` 不需要 `file`；`builtin.manager` 由内核注册。

### 6.2 动态更新（`ui.panel.update`）

```jsonc
// kind = "html"：整段 HTML，主程序用 QTextBrowser 渲染（无 JS）
{ "panelId": "hub.panel", "kind": "html", "html": "<b>运行中</b>" }

// kind = "kv"：只有键值行，主程序渲染成表格
{ "panelId": "hub.panel", "kind": "kv",
  "rows": [ { "label": "监听端口", "value": "8418", "level": "info" },
            { "label": "连接数",   "value": "3",    "level": "ok"   } ] }
```

`level` ∈ `info` / `ok` / `warn` / `error`。

**推送时机**：面板首次可见时内核发 `host.panel.pull`，插件再回 `ui.panel.update`。
**禁止**在 `Ready` 阶段主动推——N 个插件同时推 HTML 会让启动肉眼可见地卡。

---

## 7. 示例插件骨架（Node，零依赖）

> 下面是最小骨架。**实际开发建议直接用 SDK**：`sdk/node/xpr.cjs` 封装了握手、事件、
> RPC、超时与回包，插件作者不用碰管道与帧（详见 `sdk/node/README.md`）。
> 裸协议写法的价值是「协议只有这些，没有魔法」。

```jsonc
// ExPlugin/pingpong/plugin.json
{
  "apiVersion": 1,
  "id": "pingpong",
  "name": "乒乓",
  "version": "1.0.0",
  "runtime": { "type": "process", "entry": "node.exe", "args": ["main.js", "--host-bridge"], "stdio": "rpc" },
  "permissions": ["chat.read", "chat.sendAsUser"],
  "subscriptions": ["chat.message.inbound"]
}
```

```js
// ExPlugin/pingpong/main.js —— 只依赖 node 内置模块
const readline = require('node:readline');

const send = (obj) => process.stdout.write(JSON.stringify(obj) + '\n');
const rl = readline.createInterface({ input: process.stdin });

rl.on('line', (line) => {
  let msg;
  try { msg = JSON.parse(line); } catch { return; }
  if (msg.method === 'host.welcome') return;

  if (msg.method === 'host.event' && msg.params.topic === 'chat.message.inbound') {
    const m = msg.params.payload.message;
    if (m.text === '!ping') {
      send({ jsonrpc: '2.0', id: 'r1', method: 'chat.sendAsUser',
             params: { conversationId: m.conversationId, text: 'pong' } });
    }
  }
  if (msg.id && msg.method === 'host.ping') {
    send({ jsonrpc: '2.0', id: msg.id, result: {} });
  }
});

send({ jsonrpc: '2.0', id: 'hello', method: 'plugin.hello',
       params: { apiVersion: 1, pluginVersion: '1.0.0' } });
```

---

## 8. JavaScript SDK

`sdk/node/xpr.cjs` 是零依赖单文件 SDK，提供与 C++ 插件等价的能力，但不依赖 ABI：

```js
const { connect } = require('./xpr.cjs');
const host = connect();                       // 自动握手

host.on('chat.message.inbound', (p) => {      // 订阅（需清单声明）
  if (p.message.text === '!ping') host.chat.send(p.message.conversationId, 'pong');
});
```

| SDK 调用 | 对应方法 |
|---|---|
| `host.chat.send` / `.history` | `chat.sendAsUser` / `chat.history` |
| `host.conv.list` | `conv.list` |
| `host.notify` | `host.notify` |
| `host.ui.statusbar` / `.panel` | `ui.statusbar.set` / `ui.panel.update` |
| `host.config.*` / `host.store.*` | `host.config.*` / `host.storage.*` |
| `host.log.*` / `host.trace` | `host.log` / 只写 stderr |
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
| v1（M2 实现） | 2026-12-14 | 内核侧已实现 1.1 节的 12 个方法；`ui.panel.update` 目前只暂存数据（渲染在 M3）；权限只记录不拦截（M4 强制） |
| v1（M3 实现） | 2026-12-14 | 面板改为渲染器查表：`html` / `kv` / `builtin.manager`；`ui.panel.update` 已真正渲染到 kv 面板；未注册渲染器显示占位提示 |
| v1（M6 SDK） | 2026-12-14 | 新增 `sdk/node/xpr.cjs`，JS 插件可直接用 `host.chat.send` 等语义化调用；脚本须为 `.cjs` |
