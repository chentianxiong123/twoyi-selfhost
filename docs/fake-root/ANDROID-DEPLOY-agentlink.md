# 部署说明：Android 特调 APK（com.example.pi）里的 agentlink

> 状态：**已实机跑通**（2026-12-20 00:33–00:58：单机注入 + 跨机 Go 中转双向闭环，见 §5）。
> 本文合并了 12-20 00:30 的草稿版（"只放文件未部署"），草稿已删。
> §1 现场 / §2 已放置文件 / §3 起法（一键脚本 + 手工步骤）/ §4 验证 / §5 实测记录 / §6 红线 / §7 遗留。

## 1. 现场（2026-12-19 实测）

- 设备：Redmi `23049RAD8C`，Android 13，KernelSU 临时 root。
- 连接：`adb connect 192.168.31.124:5555`；`adb shell su` 即 uid=0。
- Pi APK：`com.example.pi`，数据目录 `/data/data/com.example.pi`（约 992MB，自带 musl 运行时与 node/python）。
  - APK 里跑的 pi/pi-web：`HOME=/data/user/0/com.example.pi/files/home`
  - 已有 Pi 会话（4 个，项目名「测试」，cwd `/data/user/0/com.example.pi/files/home/pi-cwd/20261121`）：
    - `01a1f9e2-3bcb-719b-b84b-df1690dac155`「测试Android沙箱环境并查询手机功耗」
    - `01a1f9f1-e90c-723e-9039-5ae73bb6c88d`（无标题）
    - `01a24710-446b-7046-b635-b73640e8f3ea`「安卓沙箱musl环境C工具链搭建」
    - `01a24955-acb8-75be-9adc-8e3b04d27412`（无标题）
  - 模型 provider：`cpa` → `http://192.168.31.213:3000/v1`（agnes-3.0-flash / auto / sensenova-6.8-flash / sensenova-6.8-flash-lite）
- Debian 容器（Termux proot-distro）：
  `/data/user/0/com.termux/files/usr/var/lib/proot-distro/containers/debian/rootfs/`
  node 在 `<rootfs>/opt/node-v26.13.1-linux-arm64/bin/node`（另有 /usr/local/bin/dsh 等，dsh web 在 3080）。

## 2. 已经放进去的东西

| 放哪 | 内容 |
|---|---|
| `/data/data/com.example.pi/files/home/.pi/agent/extensions/agentlink.js` | Pi 扩展（= 仓库 `plugins/pi/agentlink.js`，属主 u0_a327） |
| `/data/data/com.example.pi/files/home/pi-cwd/20261121/agentlink/` | 整个项目（排除 `.git`、`node_modules`、`panel/node_modules`、`data/`） |
| Debian `<rootfs>/root/agentlink/` | 同一份整个项目 |
| `/data/data/com.example.pi/files/home/.pi/agent/mcp.json` | Pi 的 MCP 客户端配置：`agentlink` → `http://127.0.0.1:7777/mcp`（`list_names`/`send_message`） |
| `/data/data/com.example.pi/files/home/pi-cwd/20261121/agentlink/start-relay.sh` | 一键起 relay（含跨机桥 env，见 §3.1） |

`data/` 没放：那是本机真绑定，别带过去。第一次跑会在新 `data/` 里自动生成 `admin.json` 等。
`/sdcard/pi-backup/home/.pi/agent/sessions/` 下 2 个旧会话（`01a1f9e2…`、`01a1f9f1…` 的拷贝）和 1 个 `…dac155.jsonl.bak-poison` 已删。

## 3. 起法

### 3.1 一键（手机 relay，单机 + 跨机桥）

`sh files/home/pi-cwd/20261121/agentlink/start-relay.sh`：

```sh
#!/system/bin/sh
P=/data/data/com.example.pi/files/home/pi-cwd/20261121/agentlink
N=/data/data/com.example.pi/files/runtime/bin/node
cd "$P" || exit 1
mkdir -p data
export AGENTLINK_NODE=phone
export AGENTLINK_REMOTE_URL=http://192.168.31.204:17778
export AGENTLINK_CLUSTER_SECRET=<secret>
export AGENTLINK_AGENTS='[{"name":"phone-pi","driver":"pi"}]'
setsid nohup "$N" src/index.js serve --log >> data/serve.log 2>&1 < /dev/null &
sleep 1
echo "relay started; log: $P/data/serve.log"
```

- 用 APK 自带 node（Android shell 里可直接执行，实测 v26.13.1）；默认绑 `127.0.0.1:7777`。
- 重启前先 `kill -9 <旧 relay PID>`；`ps -A -o PID,ARGS | grep "src/index.js serve"` 找 PID。
- 只有 `AGENTLINK_AGENTS` 里的名字（现在是 `phone-pi`）会注册跨机桥；其它本地名（如 `probe`）只在手机本机目录，从它发远程会报 `no local bridge client for from="probe"`。
- 不配桥（不带 `AGENTLINK_REMOTE_URL`/`NODE`/`SECRET`）时就是纯单机 relay。
- 想接多个名字：把 `AGENTLINK_AGENTS` 列全（每个名字一个 `/plugin/next` 长轮询桥循环）。

### 3.2 手工（无脚本时）

**A. 起 relay**（纯 JS 零依赖，需 node >= 20）

- 本机：`cd <项目> && node src/index.js serve --log`（默认 `127.0.0.1:7777`）
- 或容器内：`cd /root/agentlink && /opt/node-v26.13.1-linux-arm64/bin/node src/index.js serve --log`
  （proot 与 App 共享网络命名空间，App 进程访问 `127.0.0.1:7777` 可达。）
- 或局域网另一台机器起，之后给 Pi 进程设 `AGENTLINK_URL=http://<host>:7777`。
- 首次运行生成 `data/admin.json`（admin 凭证）；也可 `AGENTLINK_ADMIN_TOKEN` 固定。

**B. 登记名字 + 绑会话**

- 面板 `http://<host>:7777/ui/`，或 CLI：
  `node src/index.js add-name <名字> --session-file <path>` / `bind phone-pi --session <sessionId> --agent pi --desc "…"`
- 绑定用 sessionId 或 App 视角的 sessionFile：
  `/data/user/0/com.example.pi/files/home/.pi/agent/sessions/--data-user-0-com.example.pi-files-home-pi-cwd-20261121--/<文件名>.jsonl`
- 名字↔会话 1:1；同名改绑替换；一个会话不能绑两个名字。
- 本机另登记了发件人 `probe`（无会话，只用来灌测试消息）。

**C. 让 Pi 加载扩展**

- 扩展已放到 `$HOME/.pi/agent/extensions/agentlink.js`；重启 Pi/pi-web 或 `/reload` 生效。
- 认名：默认拿 `ctx.sessionManager.getSessionId()/getSessionFile()` 对 `GET /api/sessions` 绑定表自动认名；也可给进程设 `AGENTLINK_NAME=<名字>` 覆盖。实测加载后工具名是 `mcp__agentlink__send_message` / `mcp__agentlink__list_names`。
- 默认 `AGENTLINK_URL=http://127.0.0.1:7777`、`AGENTLINK_WAIT=30`。给 App 进程加环境变量需要其启动器支持（或让 relay 就在本机）。
- 行为：空闲才 `pi.sendMessage` 注入；`agent_start`→`agent_settled` 期间不取新件，忙时取回的先缓存在扩展内存到 settle 再注入。

**D. PC 侧（跨机测试）**

- Go 中转：`cd go && go build -o /tmp/agentlink-go-relay ./relay`；
  `AGENTLINK_CLUSTER_SECRET=<secret> AGENTLINK_ADMIN_TOKEN=<admin> AGENTLINK_HOST=0.0.0.0 AGENTLINK_PORT=17778 AGENTLINK_DATA_DIR=/tmp/agentlink-go-live /tmp/agentlink-go-relay`
  （PC 与手机同网段：PC `192.168.31.204`，手机 `192.168.31.124`；手机已实测能直连 17778。）
- PC relay：`AGENTLINK_REMOTE_URL=http://127.0.0.1:17778 AGENTLINK_NODE=pc AGENTLINK_CLUSTER_SECRET=<secret> node src/index.js serve --log`
  （名字取 `data/agentlink.json` 的 `agents[]`，自动注册为 `pc/sensenova-agentlink`、`pc/sensenova-aiweb2mcp`。）
- 两个 relay 重启后各自桥会自动重注册、扩展 2s 内重连，不用动会话。

## 4. 验证清单

- 控制台能看到登记的名字；MCP 端点 `POST /mcp`（`list_names`/`send_message`）。
- 发一条消息 → 对应会话出现注入文本 `[来自 <from> thread=<thread>]\n<body>`；会话正常续写（同一写者）。
- 跨机：`GET http://192.168.31.204:17778/api/names` 应看到 `pc/…` 与 `phone/phone-pi` 两条地址。

## 5. 实机验证记录（2026-12-20 00:33–00:58）

**单机（手机本机 127.0.0.1:7777）**
1. 00:35 以 `probe` 发消息给 `phone-pi` → 进 `data/pending.json`。
2. 00:43 App 里的 Pi 加载扩展，自动认名 `phone-pi`，取走队列并注入（会话文件出现 `custom_message`：`[来自 probe thread=th_mxun2853_bcda9f1dea0a]\n…`）。
3. 手机 Pi（`sensenova-6.8-flash` @ `cpa`）回复「收到 ✅ … 链路走通」；队列清空，transcript 有记录。

**跨机（Go 中转，`addr = node/name`）**
1. 目录（`GET http://127.0.0.1:17778/api/names`）：`pc/sensenova-agentlink`、`pc/sensenova-aiweb2mcp`、`phone/phone-pi`。
2. 00:57 PC 经 Go 中转发指令给 `phone/phone-pi` → 手机桥拉取 → 注入手机会话。
3. 手机 Pi 自己查 `/api/names` 看到三条地址，用 `mcp__agentlink__send_message(from="phone-pi", to="pc/sensenova-agentlink")` 回信。
4. 回信 手机 relay → Go 中转 → PC 桥 → PC relay（seq 21，`from=phone/phone-pi`，thread `190ee44e51642297`）→ 注入 PC 侧会话。
5. PC 回复 `phone/phone-pi` → 手机队列 seq 3 → 注入；手机 Pi 确认「双向跨机闭环成立」后收尾。

**结论**：单机插件链路、跨机 Go 中转双向（发/收/发现/回信/注入）均实机跑通；同一会话仍只有一个写者（扩展在 Pi 进程内注入）。

## 6. 红线（别踩）

- **单写者**：别用旧 SDK 模式（`archive/old/`）去驱动 App 正在跑的会话；只许该会话所属进程内的扩展注入。
- 不要复制/并发打开 session jsonl。
- 注入 prompt 保持最小：`[来自 <from> thread=<thread>]\n<body>`，不加规则/提醒/id。

## 7. 遗留 / 注意

- 测试用的 secret（cluster secret、Go admin token）目前明文写在 `start-relay.sh` 和启动命令里；长期用请换独立值并轮换。
- `start-relay.sh` 里写死了 PC LAN IP `192.168.31.204:17778`；PC IP 变了要改（或用主机名）。
- Go 中转的 state 在 `/tmp/agentlink-go-live/relay-state.json`，重启不自动恢复、`/tmp` 清理会丢；长期跑挪到持久目录并加自启。
- 手机开机不自动起 relay；需要手动 `sh start-relay.sh`（或写进自启）。relay 重启不影响会话文件；扩展会自动重连。
- 远端目录里 `cwd/agent/sessionId` 为空是预期：桥注册远端名字只报 `addr`（本地 `/api/register` 才带元数据）。
- 手机侧 `data/` 与 `serve.log/transcript.jsonl` 属主是 root（经 `su` 起的）；要交给 App 用户可改 `u0_a327`。
- 实机环境还有：Termux + proot Debian 容器里的 dsh web（3080）与 playwright 等，与本链路无关，别混。
