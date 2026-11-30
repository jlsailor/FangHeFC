# 方盒 FC · 飞牛 NAS 网页版 1.0

飞牛运行一个 Docker 容器，电脑和手机的浏览器使用 FCEUmm WebAssembly 核心运行游戏。内置原创试玩卡带《拾星》，解压自己的 `.nes` 文件后即可加入游戏库。一个部署使用一个访问密码和一套共享存档。

## 部署到飞牛

**Intel / AMD 的 x86-64 飞牛可用离线包**。把包解压到 NAS 上单独的项目目录。在飞牛 Docker 的镜像管理中导入 `fanghefc-nas-amd64.tar.gz`。也可以进入项目目录执行以下命令。

```sh
docker load -i fanghefc-nas-amd64.tar.gz
```

**ARM64 或使用源码部署**。下载并解压完整仓库，以含 `compose.yaml` 的目录作为项目目录。首次构建需要能拉取支持本机架构的 `python:3.13-alpine` 镜像。WASM 核心和服务依赖已随仓库提供。

两种部署方式接下来使用相同的步骤。

1. 在项目目录将 `.env.example` 复制为 `.env`，用文本编辑器设置 `FC_PASSWORD`，建议使用至少 12 位的独立长密码。含 `$` 或 `#` 时把密码放在英文单引号内。
2. 将 `FC_ROM_DIR` 改为飞牛文件管理器显示的游戏目录**完整本机路径**。保留 `./roms` 也可以，这时把卡带放进项目下的 `roms` 文件夹。容器按只读方式挂载游戏目录。默认的 `FC_DATA_DIR=fanghe-data` 使用 Docker 持久卷保存进度。
3. 在飞牛 Docker 应用中，用该目录及其中的 `compose.yaml` 创建 Compose 项目并启动。部分版本的界面称为“项目”。确保 `.env` 和 `compose.yaml` 位于同一目录，也可以在该目录运行下方命令。
4. 在局域网打开 `http://飞牛的局域网IP:8787`，输入游戏访问密码。先启动《拾星》确认画面正常，再试自己的卡带。

```sh
docker compose up -d
docker compose ps
```

如端口已占用，修改 `FC_PORT` 后再次运行 `docker compose up -d`。从仓库更新源代码时使用 `docker compose up -d --build`。离线更新时导入新镜像后重新创建容器，沿用同一项目名和存档卷。

## 从公网访问

把域名或 DDNS 指向家中公网地址。在反向代理上为游戏域名配置有效的 HTTPS 证书，后端填 `http://飞牛局域网IP:8787`。以公网 IPv4 为例，可以把路由器外部 TCP 8443 转到反向代理监听 HTTPS 的端口，手机再访问 `https://你的域名:8443/`。如果使用公网 IPv6，在路由器放行该代理的 HTTPS 端口，客户端网络也需要支持 IPv6。

先确认 HTTPS 页面可以打开，再将 `.env` 中的 `FC_COOKIE_SECURE` 改成 `1` 并重新创建容器。这样登录 Cookie 只通过 HTTPS 发送。公网只需开放这个游戏 HTTPS 入口。最后关闭手机 Wi-Fi，用移动数据登录、启动游戏并同步一次存档。

## 游戏库、操作与存档

- 搜索框按文件名过滤，支持中文。可以切换“包含子文件夹”。添加或移动卡带后，点击“重新扫描”。
- 电脑可以用键盘或浏览器识别的游戏手柄，支持本机双人。首次使用手柄时先按一下手柄按钮。手机提供 1P 触控方向键、A/B、连发、Start 和 Select。
- 1P 默认方向键移动，X / Z 为 A / B，C / V 为 A / B 连发，Enter 开始，Tab 选择。F2 暂停，F3 / F4 调速，F1 恢复原速。顶部“键位设置”可改功能快捷键、两位玩家的键盘和手柄按钮，以及各自的 A/B 连发频率。键位保存在当前浏览器。
- 游戏画面中按 Ctrl + Shift + F10 可隐藏画面并停止声音，仍在当前网页时再按一次恢复。切换到后台会暂停游戏。手柄和全屏能力取决于浏览器，外网访问推荐使用 HTTPS。
- 点击“同步存档”（默认 F5），看到“已同步到 NAS”后，可以关掉网页。在另一台设备上用同一密码打开同一张卡带，会自动读取上次的进度。返回游戏库时也会同步。直接关闭标签页前请先手动同步。
- 每份游戏内容有一份云存档，改名或移动卡带仍然可以继续。两台设备同时游玩时，旧会话遇到版本冲突会提示读取 NAS 存档，保留另一台刚同步的进度。网页版存档是独立格式。

## 数据与排查

默认存档位于 Compose 项目的 `fanghe-data` 卷内，文件名为 `fanghe.sqlite3`。停止项目后再备份该卷。重建容器会保留存档，删除卷或执行 `docker compose down -v` 会删除存档。每次重启容器后重新登录即可。

如果希望用飞牛文件管理器备份存档，将 `FC_DATA_DIR` 设为现有目录的完整路径。默认容器身份为 UID/GID 1000。挂载的卡带目录须允许该身份读取和遍历，存档目录须允许写入。可以用 `FC_UID`、`FC_GID` 对应 NAS 文件夹的实际拥有者。新建默认 Docker 存档卷时保留默认 UID/GID，或按选用的身份调整卷的所有者。

如果启动失败，运行 `docker compose logs --tail=60 fanghe` 查看密码、端口或目录权限提示。若内网 HTTP 可以访问而公网无法登录，核对转发目标、证书和访问协议。开启安全 Cookie 后，请使用 HTTPS 登录。

## 对应源码与构建

WebAssembly 文件、C 语言前端适配、浏览器界面和 Python 服务全部位于本目录。使用仓库内 `core/` 的 FCEUmm 源码编译。服务使用 Waitress 3.0.2，其发行 wheel 和许可证位于 `vendor/`。方盒 FC 与 FCEUmm 的许可见仓库根目录的 LICENSE 及 core/Authors，试玩卡带源码位于 demo/。

现成的 WASM 随包提供。要重新生成，安装带 wasm32-wasi libc 的 Clang 和 llvm-ar 工具链，设置 `WASI_SDK_PATH`，再从仓库根目录运行以下命令。也可通过 `WASI_CC` 与 `WASI_AR` 指定等效工具。本次构建使用 Debian Clang/LLD 19.1.7 和 wasi-libc。

```sh
nas/build-core.sh
node nas/test-core.mjs
```
