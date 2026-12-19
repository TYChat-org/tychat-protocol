# TYChat 协议规范 v1

> 状态：**草案（M0）**　最后更新：2026-12-13
> 本文件是服务端（Node）与客户端（Qt）之间的唯一契约。任何一方改协议，必须同步改这里。

---

## 1. 传输层

### 1.1 连接

- 协议：**TCP**，非 WebSocket。
- 默认端口：`8418`（被占用时自动 +1 递增，实际端口通过发现协议或命令行告知）。
- 服务端首包不主动发送任何数据，等待客户端发 `hello`。

### 1.2 帧格式

每个逻辑消息 = 一个帧：

```
+------------------------+----------------------------------+
| length : uint32 (BE)   | payload : bytes[length]          |
+------------------------+----------------------------------+
                            payload = UTF-8 编码的 JSON 对象
```

| 规则 | 说明 |
|---|---|
| `length` | 大端无符号 32 位，**不含**自身 4 字节 |
| `length` 范围 | `1 .. 1048576`（1 MiB）。为 0、超限或非数字一律视为协议错误，服务端立即断开 |
| 分帧 | 接收方必须缓冲半包：`buf.size() < 4 + length` 时继续等待 |
| 粘包 | 一个 TCP 读取可能包含多个帧，必须循环解析直到不足一帧 |
| 编码 | payload 必须是合法 UTF-8 JSON 对象（顶层为 `{}`，不是数组） |

**发送方参考实现（Node）**

```js
function encodeFrame(obj) {
  const body = Buffer.from(JSON.stringify(obj), 'utf8');
  const head = Buffer.allocUnsafe(4);
  head.writeUInt32BE(body.length, 0);
  return Buffer.concat([head, body]);
}
```

**接收方参考实现（Qt）**

```cpp
if (m_buf.size() < 4) return;
const quint32 n = qFromBigEndian<quint32>(m_buf.constData());
if (n == 0 || n > (1u << 20)) { emit protocolError(); return; }
if (static_cast<quint32>(m_buf.size()) < 4 + n) return;
const QByteArray body = m_buf.mid(4, n);
m_buf.remove(0, 4 + n);
// 解析 body，然后继续循环处理 m_buf 里剩下的帧
```

---

## 2. 信封（Envelope）

所有帧的 payload 都是同一个信封结构：

```json
{
  "id":   "01JDX3K8QZ7YV0N2R5T8W1A4BC",
  "type": "chat.send",
  "ts":   1765600000123,
  "seq":  0,
  "from": "u_4f2a1b9c",
  "to":   "#general",
  "body": { }
}
```

| 字段 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `id` | string | 是 | 消息唯一 ID。客户端发送时生成 UUIDv7（26 字符 Crockford Base32 或标准 36 字符 UUID 均可，服务端只当不透明字符串）。服务端主动发出的消息用 `s_` 前缀。 |
| `type` | string | 是 | 见第 3 节类型表。未知类型接收方必须忽略，不得断开。 |
| `ts` | int64 | 是 | 发送方本地毫秒时间戳，**仅用于展示**，不参与排序。 |
| `seq` | int64 | 是 | 服务端分配的全局单调递增序号，用于权威排序与断点补拉。客户端发送时填 `0`。 |
| `from` | string | 条件 | 发送者 `user_id`。`hello` 阶段可为空串。 |
| `to` | string | 条件 | 目标：频道 `#channel_id` 或私聊对端 `u_xxx`。握手类消息为空串。 |
| `body` | object | 是 | 类型相关的负载，无负载时为 `{}`。 |
| `via` | string | 否 | 代发插件 id（1–64 个 ASCII 字母数字 `._-`），仅「以用户身份代发」的消息携带。客户端内核用当前插件清单 id 强制填写（忽略插件入参）；Hub 校验格式后落库，并在 `chat.recv` / `sync.chunk` 中原样回显。**它是代发标注，不是安全边界**：普通客户端直接发协议帧时 Hub 无法证伪 `via`。 |

> **三条铁律**
> 1. 排序只认 `seq`，不认 `ts`（内网时钟可能偏差数分钟）。
> 2. `id` 全局唯一，重发 / 补拉 / 多端同步全部按 `id` 去重。
> 3. 服务端**先落库再回 ack**，崩溃不丢已确认消息。

---

## 3. 消息类型

### 3.1 握手与鉴权

| type | 方向 | body | 说明 |
|---|---|---|---|
| `hello` | C→S | `{ver:int, name:string, pubkey:string, resume_token?:string}` | 连接后第一帧。`ver` 是协议大版本，当前为 `1`。 |
| `welcome` | S→C | `{server_id, server_time:int, protocol:int, max_seq:int, channels:[{id,kind,name}]}` | 协议版本不符时服务端回 `error` 并断开。 |
| `auth.join` | C→S | `{invite:string}` | 提交邀请码。 |
| `auth.ok` | S→C | `{user_id, name, channels:[{id,kind,name}], members:[...]}` | 鉴权通过，进入 READY。 |
| `auth.err` | S→C | `{code:int, message:string, retry_after?:int}` | 鉴权失败，`retry_after` 秒后可重试，为 0 表示不可重试、服务端将断开。 |

### 3.2 聊天

| type | 方向 | body | 说明 |
|---|---|---|---|
| `chat.send` | C→S | `{kind:"text", text:string, reply_to?:string}` | 发送消息。`to` 必须是合法频道或私聊对端。信封可带可选顶层 `via`（代发插件 id，见 §2）；`via` 格式非法时服务端拒绝（错误帧），不落库不广播。 |
| `chat.ack` | S→C | `{id:string, seq:int}` | 确认落库。`id` 回显客户端的消息 ID。 |
| `chat.recv` | S→C | 完整信封 | 服务端推送给目标成员的消息，`seq` 已填充。 |

**单聊投递规则**：`to` 为 `u_bob` 时，服务端把消息同时投递给发送者（用于多端同步）和 `u_bob`。私聊的落库归属频道为 `dm:<min(a,b)>:<max(a,b)>` 合成的稳定 ID。

**群聊投递规则**：`to` 为 `#chan` 时，投递给该频道所有成员（含发送者）。

### 3.3 同步与补拉

| type | 方向 | body | 说明 |
|---|---|---|---|
| `sync.pull` | C→S | `{channel:string, after_seq:int, limit?:int}` | 拉取 `seq > after_seq` 的消息。`limit` 默认 100，上限 500。 |
| `sync.chunk` | S→C | `{channel:string, msgs:[envelope...], has_more:bool}` | 返回一批消息，`msgs` 按 `seq` 升序。`has_more` 为真时客户端应继续按最后一条 `seq` 拉取。 |

### 3.4 状态

| type | 方向 | body | 说明 |
|---|---|---|---|
| `presence` | S→C | `{channel?:string, users:[{id,name,online:bool}]}` | 无 `channel` 时表示全局成员表；有 `channel` 时表示该频道在线情况。 |
| `typing` | C→S / S→C | `{channel:string, user?:string}` | 正在输入提示，5 秒内不重复发送。 |
| `read.mark` | C→S | `{channel:string, seq:int}` | 已读水位，用于未读计数与已读回执。 |

### 3.5 心跳

| type | 方向 | body | 说明 |
|---|---|---|---|
| `ping` | C→S | `{}` | 客户端每 **15 s** 发送一次。 |
| `pong` | S→C | `{time:int}` | 服务端回显自己当前毫秒时间。 |

超时判定：客户端连续 **45 s** 未收到任何帧（包括 pong）即判定连接已死，主动 `abort()` 并进入重连。服务端同理，连续 45 s 未收到帧则关闭连接。

### 3.6 错误

| type | 方向 | body | 说明 |
|---|---|---|---|
| `error` | S→C | `{code:int, message:string, ref?:string}` | `ref` 为出错的原消息 `id`（若能确定）。致命错误（见错误码表）随后服务端断开连接。 |

#### 错误码表

| code | 常量 | 致命 | 含义 |
|---|---|---|---|
| 1001 | `PROTOCOL_MISMATCH` | 是 | 协议版本不兼容 |
| 1002 | `BAD_FRAME` | 是 | 帧格式或 JSON 非法 |
| 1003 | `UNAUTHORIZED` | 是 | 未鉴权就发送业务消息 |
| 1004 | `BAD_INVITE` | 否 | 邀请码错误（可重试） |
| 1005 | `RATE_LIMITED` | 否 | 触发限流 |
| 1006 | `NOT_FOUND` | 否 | 频道或用户不存在 |
| 1007 | `PAYLOAD_TOO_LARGE` | 是 | 单帧超过 1 MiB |
| 1008 | `NAME_TAKEN` | 否 | 昵称冲突（服务端会自动加后缀，一般不会触发） |
| 1009 | `SERVER_ERROR` | 否 | 服务端内部错误，可重试 |
| 1010 | `FORBIDDEN` | 是 | 该 IP 已被管理员封禁（连接随后关闭，重连会再次被拒） |

---

## 4. 连接状态机

### 4.1 客户端

```
        ┌──────────────┐
        │  DISCOVERED  │  （通过 UDP 或配置得知 hub 地址）
        └──────┬───────┘
               │ connect()
        ┌──────▼───────┐
        │  CONNECTING  │──失败/超时(5s)──┐
        └──────┬───────┘                 │
               │ 成功，发 hello          │
        ┌──────▼───────┐                 │
        │  HELLO_SENT  │──welcome────────┤
        └──────┬───────┘                 │
               │                         │
        ┌──────▼───────┐                 │
        │   AUTH_SENT  │──auth.ok────────┤
        └──────┬───────┘                 │
               │                         │
        ┌──────▼───────┐                 │
        │    READY     │◄────────────────┘
        └──────┬───────┘
               │ 断开 / 心跳超时
        ┌──────▼───────┐
        │  RECONNECT   │ 指数退避：1,2,4,8,16,30s（上限30s，±20% 抖动）
        └──────────────┘
```

### 4.2 重连后的恢复

READY 状态下客户端记录每个频道已收到的最大 `seq`（`lastSeq[channel]`）。重连成功后：

1. 重新 `hello` + `auth.join`（携带 `resume_token` 可跳过邀请码，见下）。
2. 对每个 `lastSeq` 非零的频道发 `sync.pull{after_seq:lastSeq}`。
3. 按 `id` 去重后按 `seq` 插入消息模型。

`resume_token`：`auth.ok` 下发的一次性令牌，有效期 10 分钟，绑定 `user_id`。重连时 `hello` 带上它，服务端可直接放行避免重新输入邀请码。

---

## 5. 发现协议（UDP 广播）

| 项 | 值 |
|---|---|
| 端口 | `47811`（UDP，固定） |
| 广播地址 | `255.255.255.255`，同时向每个非回环接口的定向广播地址各发一份 |
| 编码 | UTF-8 纯文本，竖线分隔 |

### 5.1 客户端 → 广播

```
TYCHAT1|DISCOVER
```

### 5.2 Hub → 应答（单播回给请求方源地址）

```
TYCHAT1|ADVERTISE|{"id":"srv_01a26e1e","port":8418,"name":"研发部","ver":"0.1.0","users":12,"proto":1}
```

| 字段 | 说明 |
|---|---|
| `id` | Hub 的 server_id，**客户端据此去重**（同一 Hub 会从多个网卡各回一份） |
| `port` | TCP 聊天端口 |
| `name` | Hub 显示名 |
| `ver` | Hub 版本 |
| `users` | 当前在线人数 |
| `proto` | 协议版本 |

### 5.3 客户端行为

- 发出 `DISCOVER` 后等待 **1.5 s**，收集所有应答。
- 多个应答时按如下优先级选择：`上次连接过的 server_id` > `在线人数多` > `先到先得`。
- 无人应答 → 询问用户是否在本机启动 Hub。
- 用户手动输入 `IP:端口` 时，跳过发现直接连接。

---

## 5.5 文件传输

文件**不走 TCP 聊天连接**（大文件会阻塞消息），由 Hub 额外提供一个 HTTP 服务。

### 5.5.1 端口

| 项 | 值 |
|---|---|
| 默认端口 | TCP 端口 + 1（即 `8419`） |
| 发现广播 | `ADVERTISE` 里带 `http` 字段 |

### 5.5.2 鉴权

登录成功后 `auth.ok` 会下发 `file_token`（随机字符串，绑定 `user_id`，连接断开即失效）。
所有文件请求必须携带：

```
Authorization: Bearer <file_token>
```

### 5.5.3 上传

```
POST /api/files
Authorization: Bearer <token>
Content-Type: application/octet-stream
X-TyChat-Filename: <URL 编码的文件名>
Content-Length: <字节数>

<原始文件字节>
```

成功返回：

```json
{
  "id": "f_01a26f...",
  "name": "报告.docx",
  "size": 12345,
  "sha256": "9f86d081884c7d65...",
  "mime": "application/octet-stream"
}
```

失败返回 `{ "error": "too_large" | "unauthorized" | "bad_request" }` 与对应 HTTP 状态码。

### 5.5.4 下载

```
GET /api/files/<id>
Authorization: Bearer <token>
```

返回文件字节，带 `Content-Disposition`、`Content-Type` 与 `X-TyChat-Sha256`（文件内容 SHA-256，客户端可据此校验）。

状态码：`200` 成功；`401` 未携带/无效 token；`404` 文件不存在。

### 5.5.5 发送文件消息

上传拿到 `id` 后，用普通的 `chat.send` 发一条 `kind` 为 `file` 的消息：

```json
{
  "type": "chat.send",
  "to": "#general",
  "body": {
    "kind": "file",
    "file": {
      "id": "f_01a26f...",
      "name": "报告.docx",
      "size": 12345,
      "mime": "application/octet-stream",
      "sha256": "9f86d081884c7d65..."
    }
  }
}
```

接收方收到后点击附件，用 `GET /api/files/<id>` 下载。

### 5.5.6 限制

| 项 | 值 |
|---|---|
| 单文件上限 | 200 MiB |
| 允许类型 | 不限（内网自用） |
| 存储位置 | Hub 数据目录下的 `files/` |
| 清理 | 不做自动清理，由管理员手动删 |

---

## 6. 数据模型

服务端 SQLite（`%APPDATA%\TYChat\data\tychat.db`，WAL 模式）：

```sql
CREATE TABLE IF NOT EXISTS users (
  id TEXT PRIMARY KEY, name TEXT NOT NULL, pubkey TEXT,
  last_seen INTEGER NOT NULL DEFAULT 0,
  banned INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS channels (
  id TEXT PRIMARY KEY, name TEXT NOT NULL,
  kind TEXT NOT NULL CHECK(kind IN ('channel','dm')),
  created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS members (
  channel TEXT NOT NULL, user TEXT NOT NULL,
  role TEXT NOT NULL DEFAULT 'member',
  joined_at INTEGER NOT NULL,
  PRIMARY KEY (channel, user)
);

CREATE TABLE IF NOT EXISTS messages (
  id TEXT PRIMARY KEY, channel TEXT NOT NULL, sender TEXT NOT NULL,
  seq INTEGER NOT NULL, ts INTEGER NOT NULL, kind TEXT NOT NULL,
  body TEXT NOT NULL, reply_to TEXT, via TEXT
);
CREATE INDEX IF NOT EXISTS idx_messages_channel_seq ON messages(channel, seq);

CREATE TABLE IF NOT EXISTS cursors (
  user TEXT NOT NULL, channel TEXT NOT NULL,
  last_read_seq INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (user, channel)
);
```

`seq` 全局单调，由服务端维护一个计数器（启动时 `MAX(seq)` 恢复）。

---

## 7. 典型时序

### 7.1 首次登录

```
C                          S
|-- connect ----------------->
|<--------- （等待） ---------|
|-- hello{ver:1,name,pubkey} >
|<-- welcome{...max_seq} -----|
|-- auth.join{invite} ------->
|<-- auth.ok{user_id,...} ----|
|<-- presence{users[]} -------|
|-- ping (每 15s) ----------->
|<-- pong --------------------|
```

### 7.2 群聊发送

```
C1                         S                         C2
|-- chat.send{to:"#dev"} -->
|                          |-- 分配 seq=1024，落库
|<-- chat.ack{id,seq:1024}--|
|<-- chat.recv{seq:1024} ---|------------------------>-- chat.recv{seq:1024}
```

### 7.3 断线补拉

```
C                          S
|-- hello{resume_token} --->
|<-- welcome ---------------|
|-- auth.join{resume_token} >
|<-- auth.ok ---------------|
|-- sync.pull{#dev, after_seq:1000} ->
|<-- sync.chunk{msgs:[1001..1100], has_more:true} -|
|-- sync.pull{#dev, after_seq:1100} ->
|<-- sync.chunk{msgs:[1101..1123], has_more:false} -|
```

---

## 8. 常量汇总

| 常量 | 值 |
|---|---|
| `PROTOCOL_VERSION` | `1` |
| `DEFAULT_PORT` | `8418` |
| `DISCOVERY_PORT` | `47811` |
| `MAX_FRAME_SIZE` | `1048576`（1 MiB） |
| `PING_INTERVAL_MS` | `15000` |
| `DEAD_TIMEOUT_MS` | `45000` |
| `SYNC_BATCH_LIMIT` | `100` |
| `SYNC_BATCH_MAX` | `500` |
| `RECONNECT_BACKOFF_MS` | `[1000, 2000, 4000, 8000, 16000, 30000]` |
| `DISCOVERY_WAIT_MS` | `1500` |
| `MAX_TEXT_LEN` | `8000`（字符数） |

---

## 9. 变更记录

| 版本 | 日期 | 变更 |
|---|---|---|
| v1-draft1 | 2026-12-13 | 初稿：TCP 帧、信封、握手鉴权、聊天、同步、心跳、错误码、UDP 发现 |
