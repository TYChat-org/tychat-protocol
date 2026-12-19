# .xprplugin 单文件格式（v1）

> 用途：把一个插件目录（`plugin.json` + 文件）打成一个文件，便于分发、校验、安装。
> 打包器：`sdk/xprpack.cjs`（Node 脚本，零依赖）
> 读取方：主程序 `PluginPackage`（客户端插件）与官方插件安装管理器 `OfficialPluginsSetup.cs`（客户端/服务端双实现）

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
| 272 | 112 | `reserved` | 保留区：未签名包必须全 `0`；签名扩展见 §1.1（读取方必须忽略其内容，因此旧读取方兼容签名包） |

**保留区说明**：`272..383` 共 112 字节留给后续版本（签名、时间戳等）；
`flags` 除 bit0/bit1 以外的位和 `reserved` 之外的零散位也保留，v1 读取方必须忽略。

校验顺序（读取方）：

1. 文件大小 ≥ 384 → 否则拒绝
2. `magic` 匹配、`formatVersion == 1`、`headerSize == 384`、`payloadOffset == 384` → 否则拒绝
3. `headerCrc32` 匹配偏移 `0..267` → 否则拒绝
4. `payloadSize <= 256 MiB`，且 `payloadOffset + payloadSize <= 文件大小` → 否则拒绝
5. `archiveSize <= 256 MiB`、`fileCount <= 20000` → 否则拒绝
6. `payload` 的 SHA-256 == `payloadSha256` → 否则拒绝
7. 若 `flags` bit1 = 1：先解密 `payload`（见 §2.1），失败则拒绝
8. zlib 解压，输出不得超过 `archiveSize`（且 `archiveSize <= 256 MiB`）→ 否则拒绝；解压结果长度必须等于 `archiveSize`

### 输入上限（v1 读取方强制）

| 项 | 上限 | 说明 |
|---|---:|---|
| `payloadSize` | 256 MiB | 压缩/加密后的 payload 字节数；读取方分配缓冲前检查 |
| `archiveSize` | 256 MiB | 解压后 `XARCH1` 归档总字节数（即解压总量上限）；解压输出按声明值封顶 |
| `fileCount` | 20000 | 头部与归档的条目数（两者必须相等且不超限） |
| 单个 `dataSize` | 128 MiB | 单个条目的文件字节数 |

读取方必须先检查上限再分配/解压，禁止仅按头部声明的数值预分配内存；打包器不得产出超过上述上限的包。

---

### 1.1 保留区里的发布者签名扩展（Ed25519，可选）

未签名包的 `reserved` 全为 `0`；签名包在这 112 字节里放 Ed25519 公钥（32 字节）与签名（64 字节），布局恰好 112 字节：

| 相对 `reserved` 偏移 | 长度 | 字段 | 说明 |
|---|---|---|---|
| 0 | 4 | `sigMagic` | ASCII `XSIG`（未签名包该区全 0，不写 `XSIG`） |
| 4 | 1 | `sigAlg` | `1` = Ed25519 |
| 5 | 3 | 保留 | 0 |
| 8 | 32 | `publisherKey` | 发布者公钥（Ed25519 raw，32 字节） |
| 40 | 64 | `signature` | Ed25519 签名（64 字节） |
| 104 | 8 | 保留 | 0 |

**签名输入**：整个文件字节（header + payload，含 CRC 与其它字段），但把 `reserved` 整段 `272..383`（112 字节）清零后的内容。验证时同样清零后再验签。
因此除 `reserved` 之外的任何改动（header 任一字段、payload 任一字节）都会令验签失败；`publisherKey` / `signature` 被改也同样失败。

**发布者标识**：`keyId = SHA-256(publisherKey)` 的 hex 前 16 个字符（公钥指纹，供 UI / 信任记录使用）。
**兼容性**：旧读取方按本规范忽略 `reserved`，签名包仍可按基础格式解包（只是不验签）；验签方先做基础格式校验再做签名校验。
**未签名包**：验签结论为 `{signed:false}`，不得当作「签名有效」。

**工具**：`node xprpack.cjs <插件目录> --sign <Ed25519私钥.pem>`（PKCS#8 PEM，可与 `--watch` 同用）；`node xprpack.cjs --verify <包.xprplugin>`（有效退出 0，无效或未签名退出 1）。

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

- 非空，UTF-8 编码后 ≤ 1024 字节，必须是合法 UTF-8
- 不得以 `/` 开头、不得含 `\`、不得含 `:`（盘符）
- 不得含控制字符或 Windows 非法字符 `< > " | ? *`
- 按 `/` 分段后不得出现空段、`.` 或 `..`；任一段不得以空格或 `.` 结尾（Windows 会截断这类名字）
- **大小写折叠去重**：路径按 Unicode 大小写折叠（不区分大小写）后必须唯一——`plugin.json` 与 `PLUGIN.JSON` 视为同一路径；折叠后也不允许出现「某条路径同时是文件又是目录」的冲突（`a` 是文件又有 `a/b`，包括大小写混写）
- **Windows 保留设备名**：任一段取第一个 `.` 之前的部分并去掉尾部空格/点后，不区分大小写不得为 `CON`、`PRN`、`AUX`、`NUL`、`COM1`..`COM9`、`LPT1`..`LPT9`（带扩展名同样拒绝，如 `CON.txt`）
- 同一路径不得重复（大小写不敏感比较）

### 必需文件（二选一）

- **客户端插件**：归档包含 `plugin.json`；解包到 `ExPlugin\<id>\plugin.json`
- **服务端插件**：归档包含 `server-plugin.json`；解包到 `ExPlugin\hub\ServerExPlugin\<id>\server-plugin.json`
- 清单原始字节的 SHA-256 必须等于头部的 `manifestSha256`，其中的 `id` 必须等于头部的 `pluginId`
- `flags` bit0 与清单类型必须一致：`0` ⇔ `plugin.json`，`1` ⇔ `server-plugin.json`
- 两类清单不能同时出现（以 `flags` 为准即可，但打包器只打其一声明的那个）

### 安全边界（v1）

- **v1 基础格式没有发布者签名**（可选签名扩展见 §1.1）：`payloadSha256`、`manifestSha256` 与头部 `headerCrc32` 只用于发现**意外损坏或单向误改**；能改动文件的人可以同时重算这些哈希，它们**不能证明来源可信，也不能防止有意的篡改**。
- `flags` bit1 的 AES-256-CBC 是**混淆级保护**（密钥内置），不是保密或认证边界。
- `reserved` 区预留给后续版本（签名等）；在引入签名之前，信任只能来自用户/管理员主动确认。

---

## 3. 安装语义

1. 全量校验通过前，**不写任何正式目录**
2. 解包到 staging 目录（`ExPlugin\.staging-<rand>\`），逐个文件写
3. 校验通过后，若 `ExPlugin\<id>` 已存在：
   - 先停掉运行中的同 id 插件（宿主/安装器负责：客户端通过停止回调或要求退出主程序，安装器检测到 TYChat/Hub 正在运行时拒绝覆盖并提示先退出）；带锁文件不能强行替换
   - 把旧目录备份到插件根目录的 `.backups\<id>-yyyyMMdd-HHmmss`（同秒重名在时间戳后接毫秒/数字、不插额外连字符，保持与插件管理面板「备份/还原」同一目录与命名格式）；备份保留，不随安装成功删除
   - 用 staging 替换正式目录；替换失败时恢复旧目录并报错
4. 失败时删除 staging，不留半成品

---

## 4. 打包器用法

```powershell
# 打一个插件目录（输出 <目录名>.xprplugin）
node sdk\xprpack.cjs path\to\plugin

# 指定输出
node sdk\xprpack.cjs path\to\plugin -o dist\MyPlugin.xprplugin

# 查看一个包的信息
node sdk\xprpack.cjs --info dist\MyPlugin.xprplugin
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

---

## 7. 插件安装器（.exe，v1 识别约定）

> `TYChat-OfficialPlugins-Setup.exe` 的导入入口（GUI「导入插件包 / 安装器…」与静默 `/import=<文件>`）除了 `.xprplugin` / `.zipx`，还按文件内容识别 **插件安装器**（`.exe`）。只读其 .NET manifest 资源，不运行该 exe、不把它复制进目标目录。

### 7.1 .NET 安装器内嵌 `.xprplugin`

- 安装器是一个 .NET Framework 程序集 `.exe`（PE + CLR）。
- 其 manifest 资源中内容以 `XPRPLUG\0` 魔数开头的，视为内嵌 `.xprplugin`；先按 §1 全量校验（输入上限、加密、路径规则、哈希、清单 id），通过后导入插件库。
- **按内容识别，资源名不限**；建议命名 `TYCHAT_PLUGIN_<id>`（现有官方管理器内嵌 `TYCHAT_PLUGIN_HUB` 与 `TYCHAT_PLUGIN_EXPLUGINMANAGER`，本身即符合本约定）。

### 7.2 旧式 zip 载荷安装器的兼容转换

资源内容以 ZIP 魔数（`PK\x03\x04`）开头时，识别器把其中的**插件目录**转换成 `.xprplugin`（同 §1 规则、加密 payload，转换完成后自校验再导入）：

- zip 根目录含 `plugin.json` 或 `server-plugin.json` → 整个根目录转换成一个包（例：`TYCHAT_HUB_PAYLOAD`）。
- 否则在 zip 内查找 `ExPlugin/<id>/`（客户端插件目录）与 `ExPlugin/hub/ServerExPlugin/<id>/`（服务端插件目录）下的 `plugin.json` / `server-plugin.json`；每个目录转换成一个包。允许这些路径带任意前导目录前缀（例：`TYCHAT_PAYLOAD` 里 `hat/dist/TYChat/ExPlugin/ExPluginManager/`）。
- 同一目录两种清单都有时以 `plugin.json` 为准（与打包器一致）。
- 转换跳过以 `.` 开头的路径段与根级 `settings/`（与打包器一致）；路径规则、大小写折叠去重、保留设备名、UTF-8、上限（§1）全套检查。某个插件目录失败记入错误汇总，不影响其它目录。
- 不含插件清单的 zip 不转换（如找不到 `plugin.json` / `server-plugin.json` 的 zip 资源会报告失败原因）。

### 7.3 安全边界与限制（v1）

- 识别器**不执行**被识别的 exe；只读 manifest 资源并校验内嵌插件包。读取有上限：exe 文件 ≤ 512 MiB、单个资源 ≤ 256 MiB、资源数 ≤ 64。
- 同一 exe 字节在同一进程内只反射加载一次；与已读取的另一版本程序集**标识冲突**时拒绝并提示重启管理器后重试。
- 识别 ≠ 信任：v1 不验证 Authenticode/发布者签名，沿用 §2.2 安全边界——哈希只防损坏、不防篡改。
- 本约定 v1 只覆盖 **.NET Framework 程序集** 形式；NSIS / Inno / 各类自解压等第三方安装器留待后续版本。
