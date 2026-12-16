# 文件传输插件契约（服务端 `FileTransferServerTool` + 客户端 `TYChatFileTransfer`）

> 状态：2026-12-16 定稿（与实现同步）
> 关联：[plugin-api.md](plugin-api.md)（XPR 客户端契约）、[server-plugin-kernel.md](server-plugin-kernel.md)（XPR-Server 内核）
> 结论：文件传输拆成两个插件——
> 服务端 **`FileTransferServerTool`**（XPR-Server 插件，提供能力 `FileTransfer`）；
> 客户端 **`TYChatFileTransfer`**（XPR 客户端插件，走 `host.file.*` 宿主代理 + 自实现 Node HTTP/Range）。
> 协议层不变：`auth.ok` 的 `file_port`/`file_token`/`max_file_size` 与 HTTP 接口保持兼容，旧客户端零改动。

---

## 1. 服务端插件：`FileTransferServerTool`

目录：`ServerExPlugin/FileTransferServerTool/`
（清单 `server-plugin.json`：`id = "FileTransferServerTool"`，`runtime.type = "in-process"`，
`permissions = ["NetListen", "StorageRead", "StorageWrite"]`，`contributes.capabilities = ["FileTransfer"]`）。

### 1.1 能力接口 `FileTransfer`（正式契约）

插件在 `activate(host)` 中 `host.provide('FileTransfer', provider)`；Hub 经
`kernel.capability('FileTransfer')` 取得唯一提供者。**接口固定为以下成员（属性/方法）**：

| 成员 | 类型 | 语义 |
|---|---|---|
| `port` | `number`（只读） | HTTP 文件服务当前端口；未启动为 `0` |
| `maxSize` | `number`（只读） | 单文件上限（字节）；未启动为 `0` |
| `issueToken(userId)` | `(string) => string\|null` | 为该用户签发本次连接用的 `file_token`；未启动返回 `null`；同用户重复签发使旧 token 失效 |
| `revokeToken(token)` | `(string) => void` | 撤销 token（连接断开时由 Hub 调用） |
| `start(port, options?)` | `async (number, {maxSize?:number}) => number` | 启动 HTTP 监听（`port=0` 随机）；返回实际端口；`maxSize` 默认 200 MiB |
| `stop()` | `async () => void` | 停止监听、撤销全部 token |

Hub 侧调用点（`server/hub.js`）：
- `main()`：`hub.start()` 之后 `provider.start(httpPort, { maxSize })`，`httpPort = args.httpPort ?? hub.port + 1`。
- `auth.ok`：`file_port = provider.port`、`file_token = provider.issueToken(userId)`、`max_file_size = provider.maxSize`。
- 连接断开：`provider.revokeToken(client.fileToken)`。
- 未启用/未信任插件：`provider` 不存在 → `file_port = 0`、`file_token = null`、`max_file_size = 0`。

> 能力名与字段名是契约：替换实现（第三方 ServerTool）只要满足上表即可。

### 1.2 HTTP 协议（保持不变）

| 方法/路径 | 鉴权 | 请求 | 响应 |
|---|---|---|---|
| `GET /api/health` | 无 | — | `200 {ok:true, maxSize}` |
| `POST /api/files` | `Authorization: Bearer <file_token>` | 原始 body；`X-TyChat-Filename: <URL 编码文件名>` | `200 {id, name, size, mime, sha256}`；`413` 超上限；`401` token 无效 |
| `GET /api/files/:id` | `Authorization: Bearer <file_token>` | 可选 `Range: bytes=start-` / `bytes=start-end` | `200`（全量，带 `Accept-Ranges: bytes`）或 `206`（带 `Content-Range`/`Content-Length`）；越界 `416`（带 `Content-Range: bytes */size`）；`404` 不存在 |

存储：`<dataDir>/files/`（`dataDir` 由 `host.info().dataDir` 提供，即 Hub 数据库所在目录）；
元数据入库：`host.store.addFile({id,name,size,mime,sha256,owner})`（需 `StorageWrite`），
下载前 `host.store.getFile(id)`（需 `StorageRead`）。

---

## 2. 客户端 `host.file.*`（宿主代理，XPR 客户端插件 → 宿主）

- 权限：**`FileTransfer`**（清单 `permissions` 中声明、用户在确认框勾选后才被授予）。
  未授权调用 → `-32003`，`error.data.required = "FileTransfer"`。
- 内核（`RpcDispatcher`）只做参数校验、权限检查并**转发到主程序 `HostCallbacks`**
  （`PluginManager::setHostCallbacks`），不实现文件逻辑。
- 主程序内置 `FileClient` 保留为「协议解析 + 代理执行器」：代理上传/下载由它实际完成
  （含 `.part` 断点续传）；`HostFileService` 让 Node 插件也能自己发 HTTP/Range。

| 方法（插件 → 宿主） | 参数 | 结果 | 说明 |
|---|---|---|---|
| `HostFileService` | `{}` | `{host, port, token, maxSize}` 或 `{}` | 当前连接的文件服务参数；`port <= 0` 或未启用时返回 `{}`。`token` 绑定当前连接，断开失效；重连后需重新获取 |
| `HostFilePickOpen` | `{}` | `{path}` 或 `{cancelled:true}` | 宿主弹「选择文件」对话框；返回用户选中的本地绝对路径 |
| `HostFilePickSave` | `{suggestedName?}` | `{path}` 或 `{cancelled:true}` | 宿主弹「保存文件」对话框 |
| `HostFileSendAsMessage` | `{conversationId, file:{id,name,size,mime?,sha256?}}` | `{id}` | 以**当前用户**身份发送 `kind=file` 消息（宿主调用 `NetClient::sendFileMessage`）；`file` 只投影 `id/name/size/mime/sha256` |
| `HostFileUpload` | `{path}` | 完成后 `{ok:true, meta}`；失败 `-32004` | **宿主代理上传**：主程序用内置 `FileClient` 上传 `path`，进度走 `FileProgress` 事件，完成后回包 |
| `HostFileDownload` | `{fileId, savePath}` | 完成后 `{ok:true, savePath}`；失败 `-32004` | **宿主代理下载**：主程序用内置 `FileClient` 下载到 `savePath`（支持 `.part` 续传） |

事件（宿主 → 插件，发布点：[MainWindow.cpp](../client/src/ui/MainWindow.cpp)）：

| topic | payload | 说明 |
|---|---|---|
| `FileProgress` | `{kind:"upload"\|"download", sent?, received?, total}` | 代理上传/下载进度（以及内置附件按钮的进度） |

### 2.1 两条传输路径

1. **插件自实现（`TYChatFileTransfer` 采用）**：
   `HostFileService` 取 `{host,port,token,maxSize}` → Node 插件用自己的 HTTP 客户端
   `POST /api/files` / `GET /api/files/:id`（含 `Range` 续传：206 追加 `.part`、200 截断重下、416 清理残片）；
   文件选择/保存走 `HostFilePickOpen` / `HostFilePickSave`；发消息走 `HostFileSendAsMessage`。
2. **宿主代理（兜底/内置 UI）**：
   `HostFileUpload` / `HostFileDownload` 由主程序内置 `FileClient` 实际完成，进度事件
   `FileProgress`，异步完成后按原 RPC id 回包。当前同一时刻只允许一个代理传输任务。

### 2.2 安全边界

- `file_token` 只通过 `HostFileService` 下发给**已获 `FileTransfer` 授权**的插件；
  确认框里应明确提示：该权限可读写当前服务上的全部文件（token 是用户维度）。
- 进程外插件仍可直接 `require('node:fs')` 绕过非 RPC 权限——`FileTransfer` 保护的是
  「拿不到 token 就无法调用文件服务」这条 RPC 路径，不阻止插件直接访问本机文件。
- `HostFileUpload/download` 只接受宿主可读/可写的路径；`upload` 路径来自 `pickOpen` 的
  用户选择（或插件自有数据目录）。

---

## 3. 客户端插件：`TYChatFileTransfer`

参考实现：`examples/ExPlugin/TYChatFileTransfer/`（可复制到 `ExPlugin/TYChatFileTransfer/` 启用）。

- 清单：`runtime.type = "process"`, `entry = "node.exe"`, `args = ["main.cjs"]`, `stdio = "rpc"`；
  `permissions = ["FileTransfer", "ChatRead"]`；`subscriptions = ["ChatMessageInbound"]`。
- 行为：
  - 收到文本消息 `!file` → `HostFilePickOpen` → Node HTTP 上传（带 `FileProgress` 风格的状态栏提示）→ `HostFileSendAsMessage` 发文件消息；
  - 收到 `kind:file` 入站消息 → `HostFileService` → 下载到插件数据目录（`.part` + `Range` 续传）→ 完成后 `UiStatusbarSet` 提示。
- 传输逻辑抽在 `lib/transfer.cjs`（纯 Node，可用 `node --test` 配合本地 mock HTTP 服务验证）。

---

## 4. 兼容性

- 协议：`auth.ok` 字段、HTTP 路径、文件消息 body 不变。
- 旧客户端：继续用内置 `FileClient`，不依赖客户端插件。
- 旧服务端插件 id `files` 已更名为 `FileTransferServerTool`；能力名 `FileTransfer` 未变。
  已信任过 `files` 的服务器升级后需重新 `trust FileTransferServerTool`（清单/ID 变更）。
