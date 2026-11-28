# Ubuntu 部署

## 改动说明

Windows 的 Winsock、线程、临界区和目录枚举接口不能直接在 Ubuntu 上使用。
当前代码保留 Windows 支持，并增加以下实现：

| 功能 | Windows | Linux |
|---|---|---|
| 监听和连接事件 | Winsock / WSAEventSelect | BSD socket / poll |
| 线程池 | CreateThread | pthread_create |
| 锁和条件变量 | SRWLOCK / CONDITION_VARIABLE | pthread mutex / condition |
| 共享计数 | Interlocked | C17 原子操作 |
| 文件枚举 | FindFirstFile / FindNextFile | opendir / readdir |
| 时间与等待 | Windows 时间 API / Sleep | clock_gettime / nanosleep |

CMake 自动选择 `network/server.c` 或 `network/server_posix.c`，
业务层使用 `network/platform.h`。SQLite 继续从仓库内源码编译。
网络发送统一处理短写；Linux 使用 `MSG_NOSIGNAL` 避免向已断开的连接发送数据时终止进程。
请求头和请求体支持分段接收，读取期间设置 15 秒单次接收超时；请求头最大 16 KiB，
请求体最大 65535 字节，不支持 chunked 请求体。

## 编译和前台验证

把整个项目复制到 Ubuntu，在项目根目录执行：

```bash
sudo apt update
sudo apt install -y build-essential cmake python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
python3 tests/smoke.py build/main
./build/main ./things
```

测试使用独立的临时目录和数据库，并占用 3000 端口，执行时不要同时运行正式服务。
手动运行后，在另一个终端检查：

```bash
curl -f http://127.0.0.1:3000/api/overview
curl -f 'http://127.0.0.1:3000/api/v1/things/search?q=%E8%81%94%E5%9F%B9'
```

启动参数是 `main <things目录>`，没有参数时会从工作目录探测 `things`。
`thing.db`、SQLite 辅助文件和 `server.log` 写入进程工作目录，首页也从工作目录的
`example.html` 读取。`mock-data` 必须与 `things` 同级，用于菜谱页面。
Linux 路径区分大小写，`TD` 目录必须保留大写。

不要复制 Windows 的 `main.exe` 或 Windows 构建目录作为 Linux 可执行文件。
应在目标 Ubuntu 或兼容的 Linux 构建环境中重新编译，且 CPU 架构要匹配。

## 安装为 systemd 服务

以下命令在源码根目录执行。首次安装采用这些固定路径：

- `/opt/iot3503/`：程序和只读数据；
- `/var/lib/iot3503/`：数据库、日志和首页；
- `/etc/systemd/system/iot3503.service`：服务配置。

先结束前台测试进程，再安装：

```bash
sudo useradd --system --user-group --home-dir /var/lib/iot3503 --shell /usr/sbin/nologin iot3503
sudo install -d -m 755 /opt/iot3503
sudo install -d -o iot3503 -g iot3503 -m 750 /var/lib/iot3503
sudo install -m 755 build/main /opt/iot3503/main
sudo cp -r things mock-data /opt/iot3503/
sudo chmod -R a+rX /opt/iot3503/things /opt/iot3503/mock-data
sudo install -o iot3503 -g iot3503 -m 644 example.html /var/lib/iot3503/example.html
sudo install -m 644 deploy/iot3503.service /etc/systemd/system/iot3503.service
sudo systemctl daemon-reload
sudo systemctl enable --now iot3503
```

若 `iot3503` 用户已存在，跳过 `useradd`。配置中的路径与上述安装路径配套，
修改部署位置时同时修改 `WorkingDirectory`、`ExecStart` 和 `ReadWritePaths`。
首次启动会新建数据库。若要保留旧数据，先停止原服务并备份，再将已有 `thing.db`
复制到 `/var/lib/iot3503/`，确保文件所有者是 `iot3503:iot3503`。

检查服务、输出和接口：

```bash
sudo systemctl status iot3503 --no-pager
sudo journalctl -u iot3503 -n 100 --no-pager
sudo tail -n 50 /var/lib/iot3503/server.log
curl -f http://127.0.0.1:3000/api/overview
```

服务会开机启动，异常退出后自动重启。停止服务使用 `sudo systemctl stop iot3503`。
当前程序收到 systemd 的终止信号后直接退出，尚未实现等待所有进行中的请求完成。

## 网络访问

程序监听 `0.0.0.0:3000`。若本机访问成功而远程失败，检查云服务器安全组及主机防火墙。
启用 UFW 且需要允许某个客户端直连时，可按实际客户端地址执行：

```bash
sudo ufw allow from <客户端IP> to any port 3000 proto tcp
```

登录接口目前仍是 mock 登录，任意非空用户名和密码都会返回模拟 token，不能作为正式鉴权。
公网部署前需要落实真实鉴权和 HTTPS；使用 Nginx 等反向代理时要为 `/ws`、`/events/`
配置 WebSocket 的 Upgrade 转发。

## 更新

JSON 数据更新后后续请求会重新读取。修改 C 代码后重新编译，在停止服务后替换程序：

```bash
cmake --build build --parallel 2
sudo systemctl stop iot3503
sudo install -m 755 build/main /opt/iot3503/main
sudo systemctl start iot3503
```

数据库和日志保存在 `/var/lib/iot3503`，更新二进制时无需删除。
