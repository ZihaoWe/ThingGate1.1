# 物关 C 服务 (IoT Thing Gateway)

基于 C17 的轻量级 HTTP/WebSocket 服务端，支持 Windows 和 Linux（Ubuntu），支持 W3C Thing Description 物模型、拓扑树、地理围栏检索、全文搜索、动态属性模拟和 WebSocket 实时推送。

Ubuntu 编译、systemd 自启动和目录权限配置见 [Ubuntu 部署说明](deploy/ubuntu.md)。

## 项目结构

```
├── main.c                         # 入口，命令行参数解析
├── sqlite3.c / sqlite3.h          # SQLite 嵌入式数据库（amalgamation）
├── CMakeLists.txt                 # CMake 构建配置
│
├── store/                         # 数据模型层
│   └── thing.c / thing.h          # 物功能表、物功能项、动作项、事件项定义
│
├── mount/                         # 设备挂载
│   └── mount.c / mount.h          # 处理设备挂载/心跳请求
│
└── network/                       # 网络层
    ├── server.c / server.h        # TCP 事件循环、WSAEventSelect 多路复用
    ├── server_posix.c             # Linux TCP 事件循环、poll 多路复用
    ├── platform.c/.h              # 跨平台 socket 类型、锁、时间和目录枚举
    ├── thread_pool.c/.h           # 线程池，并发处理 HTTP 请求
    ├── http_handler.c/.h          # HTTP 响应构造、文件发送、POST body 解析
    ├── ws_handler.c/.h            # WebSocket 握手、帧收发、SHA1/base64
    ├── thing_browser.c/.h         # ThingBrowser API 路由分发 + 全部业务端点
    ├── json_parse.c/.h            # 简易 JSON 解析（字符串/整数提取）
    ├── db_queries.c/.h            # SQLite 查询（概览、设备列表、WS 消息）
    ├── net_utils.c/.h             # TCP 精确读取工具
    └── telemetry.c/.h             # 日志系统（文件写入、连接计数）
```

## 快速开始

### 环境要求

- Ubuntu 22.04/24.04，或 Windows 10/11、Windows Server 2016+
- CMake ≥ 3.16
- Ubuntu 使用 GCC；Windows 使用现代 MinGW-w64 或支持 C17 的 MSVC
- 源码使用 UTF-8 和中文标识符，需要支持 UTF-8 标识符的编译器（旧版 GCC 8 不支持直接编译）

### Ubuntu 编译与运行

在项目根目录执行：

```bash
sudo apt update
sudo apt install -y build-essential cmake
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
./build/main ./things
```

浏览器访问 `http://服务器IP:3000/`。程序监听所有 IPv4 网卡的 3000 端口，
`thing.db` 和 `server.log` 写入当前工作目录；首页从当前工作目录读取 `example.html`。
SQLite 已包含在源码中，无需额外安装 SQLite 开发包。

可选接口回归测试（需要 Python 3，且 3000 端口未被占用）：

```bash
python3 tests/smoke.py build/main
```

测试会在临时目录启动和关闭自己的服务实例，检查 HTTP、SQLite、TD 搜索/地理检索、
分段请求、WebSocket、客户端断开、并发请求和日志。

### Windows 编译

```powershell
# 配置
cmake -S . -B cmake-build-debug -G "MinGW Makefiles"

# 编译
cmake --build cmake-build-debug --target main
```

### Windows 运行

```powershell
# 默认自动探测数据目录
.\cmake-build-debug\main.exe

# 指定 ThingBrowser 数据目录
.\cmake-build-debug\main.exe "C:\iot-server\things"
```

服务监听 `http://localhost:3000`，日志写入 `server.log`。

## API 接口

### ThingBrowser 业务接口

| 方法 | 路径 | 说明 |
|------|------|------|
| `POST` | `/api/v1/auth/login` | 登录认证，返回 mock JWT token |
| `GET` | `/api/v1/namespace/children?id=` | 拓扑树懒加载，读取 `things/topology.json` |
| `GET` | `/api/v1/things/search?q=` | 全文搜索物节点（标题+地址匹配） |
| `GET` | `/api/v1/things/geo?bbox=` | 地图视野内物点检索（经纬度过滤） |
| `GET` | `/api/v1/things/:urn` | 获取物模型详情（W3C TD JSON） |
| `GET` | `/api/v1/proxy/things/:urn/properties/:prop` | 动态属性代理（车位/人数/菜谱） |

### WebSocket 推送

| 路径 | 说明 |
|------|------|
| `/events/peopleCount` | 大楼闸门人数实时推送（500ms 间隔） |
| `/events/videoStream` | 视频流占位帧推送（2s 间隔） |

### 原有管理接口

| 方法 | 路径 | 说明 |
|------|------|------|
| `POST` | `/api/thing` | 物功能表上传（写入 SQLite） |
| `GET` | `/api/overview` | 系统概览（连接数/设备数/在线数） |
| `GET` | `/api/devices` | 设备列表（SQLite 查询） |
| `GET` | `/api/logs` | 最近 200 条日志 |

## 数据目录结构

服务运行时需要一个 `things` 目录存放物模型数据：

```
things/
├── topology.json                  # 拓扑树定义（省→市→区→物）
├── TD/
│   ├── parking-lot.json           # 物模型：联培基地停车场
│   ├── building-gate.json         # 物模型：联培基地大楼
│   ├── canteen.json               # 物模型：联培基地食堂
│   └── park.json                  # 物模型：观山湖公园
└── ../mock-data/
    └── menu.html                  # 食堂菜谱 HTML 页面
```

## 部署到 Windows 服务器

简要步骤：
1. 编译 `main.exe`，复制到服务器
2. 创建 `things/` 数据目录，放入 TD JSON 文件
3. 用 [NSSM](https://nssm.cc) 注册为 Windows 服务实现开机自启 + 崩溃重启
4. 日常改 JSON 数据无需重启，改 C 代码替换 `main.exe` 后重启服务

## 技术特点

- **SQLite 内嵌**：无需独立数据库服务；程序旁仍需部署页面和 JSON 数据文件，二进制按目标系统编译
- **事件驱动**：Windows 使用 WSAEventSelect，Linux 使用 poll，共享线程池和业务代码
- **CORS 支持**：所有响应自动包含跨域头
- **URL 解码**：自动处理前端 `encodeURIComponent` 编码的 URN
- **毫秒级日志**：`server.log` 记录所有请求/响应/连接事件
