# .xprplugin 单文件格式（v1）

> 用途：把一个插件目录（`plugin.json` + 文件）打成一个文件，便于分发、校验、安装。
> 打包器：`sdk/node/xprpack.cjs`（Node 脚本，零依赖）
> 读取方：主程序 `PluginPackage`（安装插件时解包到 `ExPlugin\<id>\`）

```
.xprplugin 文件
├── 384 字节头部（固定大小，见下）
└── payload（加密 + zlib 压缩的归档，长度 = payloadSize）
```

所有多字节整数均为**小端**（little-endian）。

---

## 1. 头部（384 字节）

| 偏移 | 长度 | 字段 | 说明 |
|---:|---:|---|---|
| 0 | 8 | `magic` | `"XPRPLUG\0"`（7 字节 ASCII + NUL） |
| 8 | 4 | `formatVersion` | 格式版本，当前 = `1` |
| 12 | 4 | `headerSize` | 头部字节数，固定 = `384` |
| 16 | 4 | `flags` | 位标记：**bit0** = 插件类型（`0` = 客户端插件，`1` = 服务端插件）；**bit1** = payload 加密（`1` = AES-256-CBC）；其余位保留为 `0` |
| 20 | 4 | `archiveSize` | 解压后的归档字节数（用于 `qUncompress` 预分配） |
| 24 | 4 | `payloadOffset` | payload 起始偏移，固定 = `384` |
| 28 | 8 | `payloadSize` | payload 字节数 |
| 36 | 32 | `payloadSha256` | **payload** 的 SHA-256（压缩后数据的哈希） |
| 68 | 4 | `archiveVersion` | 归档内部版本，当前 = `1` |
| 72 | 64 | `pluginId` | 插件 id，UTF-8，NUL 填充 |
| 136 | 64 | `pluginName` | 插件名称，UTF-8，NUL 填充 |
| 200 | 32 | `pluginVersion` | 版本号，UTF-8，NUL 填充 |
| 232 | 32 | `manifestSha256` | 清单文件（`plugin.json` 或 `server-plugin.json`）**原始字节**的 SHA-256 |
| 264 | 4 | `fileCount` | 归档内文件数（不含目录） |
| 268 | 4 | `headerCrc32` | 对偏移 `0..267` 字节（即本字段之前全部头部）计算的 CRC-32 |
| 272 | 112 | `reserved` | 保留区，必须全 `0`；读取方必须忽略其内容 |

**保留区说明**：`272..383` 共 112 字节留给后续版本（签名、时间戳等）；
`flags` 除 bit0/bit1 以外的位和 `reserved` 之外的零散位也保留，v1 读取方必须忽略。

校验顺序（读取方）：

1. 文件大小 ≥ 384 → 否则拒绝
2. `magic` 匹配、`formatVersion == 1`、`headerSize == 384`、`payloadOffset == 384` → 否则拒绝
3. `headerCrc32` 匹配偏移 `0..267` → 否则拒绝
4. `payloadOffset + payloadSize <= 文件大小` → 否则拒绝
5. `payload` 的 SHA-256 == `payloadSha256` → 否则拒绝
6. 若 `flags` bit1 = 1：先解密 `payload`（见 §2.1），失败则拒绝
7. zlib 解压得到 `archiveSize` 字节 → 否则拒绝

---

## 2. payload 与归档

### 2.1 payload 加密（`flags` bit1）

`flags` bit1 = 1 时，`payload` 的结构是：

```
IV（16 字节，随机） ‖ AES-256-CBC( PKCS7( zlib_archive ) )
```

| 项 | 规则 |
|---|---|
| 算法 | AES-256-CBC，PKCS7 填充 |
| 密钥 | `SHA-256( UTF-8("TYChat/XPRPLUG/v1/7f3a9c2e5b1d4f80") )`，32 字节（打包器与读取方内置同一口令） |
| IV | 每次打包随机生成，放在 payload 最前面 16 字节 |
| `payloadSha256` | 对**整段 payload（含 IV 的密文）**计算 |
| `archiveSize` | 解密 + 解压后归档的字节数 |
| 失败 | 哈希不符/解密失败 → 拒绝该包 |

> **这是混淆级保护**：密钥内置在打包器与读取方里，目的是让 `.xprplugin` 不能被普通压缩软件 / 文本工具
> 直接打开查看内容（让人拿到文件也看不出目录结构和明文），**不是**对抗逆向的安全边界。

`flags` bit1 = 0 是旧包（未加密，payload 直接是 zlib 流），读取方仍必须兼容。

### 2.2 归档（解密 + 解压后的内容）

zlib 压缩（RFC 1950，即 Node `zlib.deflateSync` 默认输出、去掉 Qt `qCompress` 的 4 字节前缀）。

解压后是 `XARCH1` 归档：

```
magic       8 字节  "XARCH1\0\0"
entryCount  4 字节  uint32 小端（== 头部 fileCount）
```

随后是 `entryCount` 个条目，顺序排列、无填充：

| 字段 | 长度 | 说明 |
|---|---:|---|
| `pathLen` | 2 | uint16 小端，路径字节数（1..1024） |
| `path` | `pathLen` | UTF-8 相对路径，`/` 分隔，必须指向文件 |
| `dataSize` | 4 | uint32 小端 |
| `data` | `dataSize` | 文件原始字节 |

### 路径约束（打包器与读取方都要检查）

- 非空，≤ 1024 字节，合法 UTF-8
- 不得以 `/` 开头、不得含 `\`、不得含 `:`（盘符）
- 按 `/` 分段后不得出现 `.` 或 `..`
- 同一路径不得重复
- 不允许出现在父路径被文件占用的冲突（`a` 是文件又有 `a/b`）

### 必需文件（二选一）

- **客户端插件**：归档包含 `plugin.json`；解包到 `ExPlugin\<id>\plugin.json`
- **服务端插件**：归档包含 `server-plugin.json`；解包到 `ExPlugin\hub\ServerExPlugin\<id>\server-plugin.json`
- 清单原始字节的 SHA-256 必须等于头部的 `manifestSha256`，其中的 `id` 必须等于头部的 `pluginId`
- `flags` bit0 与清单类型必须一致：`0` ⇔ `plugin.json`，`1` ⇔ `server-plugin.json`
- 两类清单不能同时出现（以 `flags` 为准即可，但打包器只打其一声明的那个）

---

## 3. 安装语义

1. 全量校验通过前，**不写任何正式目录**
2. 解包到 staging 目录（`ExPlugin\.staging-<rand>\`），逐个文件写
3. 校验通过后，若 `ExPlugin\<id>` 已存在：询问覆盖；覆盖时先备份到 `ExPlugin\.backups\`（由面板逻辑负责），再替换
4. 失败时删除 staging，不留半成品

---

## 4. 打包器用法

```powershell
# 打一个插件目录（输出 <目录名>.xprplugin）
node sdk\node\xprpack.cjs path\to\plugin

# 指定输出
node sdk\node\xprpack.cjs path\to\plugin -o dist\MyPlugin.xprplugin

# 查看一个包的信息
node sdk\node\xprpack.cjs --info dist\MyPlugin.xprplugin
```

打包器规则：

- 选清单：目录里有 `plugin.json` → 客户端插件（`flags` bit0=0）；否则有 `server-plugin.json` → 服务端插件（`flags` bit0=1）；都没有则报错
- 从清单提取 `id` / `name` / `version`
- 递归收集文件，**跳过**：以 `.` 开头的目录/文件（如 `.git`、`.backups`）、`settings\`（插件运行期数据，不能打进包）
- 路径统一成 `/` 分隔
- 先校验路径约束、必需文件、id 合法，再压缩
- 压缩后**默认加密**（AES-256-CBC，`flags` bit1=1）；加 `--no-encrypt` 可输出未加密的旧式包
- 头部的 `payloadSha256` 是**最终 payload**（加密后的密文；未加密时是 zlib 流）的哈希；`manifestSha256` 是所选清单原始字节的哈希
- 输出文件权限：普通文件

---

## 5. 版本演进

- `formatVersion` 只增不改：v2 改动必须保持 v1 可读，或主程序明确拒绝并提示升级
- 新增字段优先占用 `reserved` 区，`headerSize` 保持 384
- 读取方遇到未知 `flags` 位 → 忽略（向前兼容）

---

## 6. .zipx 插件集合

`.zipx` 是一个**标准 ZIP 文件**（只是扩展名不同），用来一次分发多个 `.xprplugin`。

| 项 | 规则 |
|---|---|
| 文件 | 标准 zip；zip 内**任意层级**的 `*.xprplugin` 都会被视为插件包，其余文件忽略 |
| 创建 | 官方插件安装管理器的「导出 .zipx 集合…」：把插件库（`PluginLibrary\`）里保留的原始 `.xprplugin` 全部打进 zip |
| 导入 | 管理器的「导入 .zipx 集合…」：逐个校验（同一套头部/哈希/解密规则）后导入插件库（`PluginLibrary\<id>\` 明文目录 + `<id>.xprplugin` 原包） |
| 静默 | `/zipx=<file.zipx>` 导入集合；`/export=<file.zipx>` 导出集合 |
| 加密 | **`.zipx` 外层不加密**（标准 zip）；其中的每个 `.xprplugin` 仍按 §2.1 加密 |

导入失败（某个包损坏/被改动）不会中断整个集合：其余包照常导入，失败项列在结果里。

组合用法：`/zipx=<集合> /install=<id> /target=client|server /DIR=<TYChat 目录>` —— 先导入整个集合，再把指定插件装到目标。
