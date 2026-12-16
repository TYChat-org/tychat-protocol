# TYChat Protocol & Contracts（tychat-protocol）

TYChat 的跨端契约唯一事实源：网络聊天协议、XPR 客户端插件契约、文件传输契约、`.xprplugin` 分发格式与一致性校验脚本。

## 内容

| 路径 | 说明 |
|---|---|
| [shared/protocol.md](shared/protocol.md) | 网络聊天协议规范（TCP 帧、信封、鉴权、发现、消息类型、文件 HTTP 接口） |
| [shared/plugin-api.h](shared/plugin-api.h) | XPR 客户端插件契约常量（C++ 头；`apiVersion = 1`：方法 / 事件 / 权限 / 槽位 / 错误码） |
| [docs/plugin-api.md](docs/plugin-api.md) | XPR 运行期契约（与 `plugin-api.h` 逐字对应，`check-contract` 校验） |
| [docs/file-transfer-contract.md](docs/file-transfer-contract.md) | 文件传输契约：服务端能力 `FileTransfer` + 客户端 `HostFile*` 宿主代理 |
| [docs/xprplugin-format.md](docs/xprplugin-format.md) | `.xprplugin` 单文件插件格式（含加密、服务端插件包）与 `.zipx` 插件集合 |
| [scripts/check-contract.mjs](scripts/check-contract.mjs) | 校验 `shared/plugin-api.h` 里的方法名都出现在 `docs/plugin-api.md` |
| [LICENSE](LICENSE) | GPL-3.0-or-later（GPLv3 全文） |

## 版本

- 当前契约版本：XPR `apiVersion = 1`；本仓首个发布 tag：`v1.0.0`
- 变更流程：先改本仓（常量 + 文档 + 校验脚本）→ 打新 tag → 各 SDK / 客户端 / Hub / 官方插件仓跟进。

## 校验

```bash
node scripts/check-contract.mjs
```

## 关联仓库（拆分后）

| 仓库 | 说明 |
|---|---|
| `TYChat-org/tychat` | 伞仓：README、部署文档、集成测试、发布编排、submodule 固定版本 |
| `TYChat-org/tychat-client` | Qt 客户端 + XPR 内核 |
| `TYChat-org/tychat-hub` | Node 服务端 + 服务端插件 SDK |
| `TYChat-org/tychat-plugin-sdk` | 客户端插件 JS SDK + `.xprplugin` 打包器 |
| `TYChat-org/tychat-plugins` | 官方插件（文件传输：客户端 + 服务端） |
| `TYChat-org/tychat-installer` | 安装器与发布脚本 |

其他仓库以 git submodule 引用本仓：

```bash
git submodule add https://github.com/TYChat-org/tychat-protocol.git third_party/tychat-protocol
```

- 客户端的契约头 include 目录：`third_party/tychat-protocol/shared`（CMake 变量 `TYCHAT_SHARED_DIR` /
  `build-client.ps1 -SharedDir` 可覆盖）。
- JS 插件 SDK 的契约常量对齐：`shared/plugin-api.h` 是唯一出处。

## License

GPL-3.0-or-later，详见 [LICENSE](LICENSE)。
