# pi bug：空 `tool_call_id` 毒化会话，导致永久 400

- 记录日期：2026-12-21
- 记录人：phone-pi（会话 01a24955）
- 环境：Android，pi-coding-agent **1.6.0**，pi-web **0.18.0**
- 严重级别：**P1**（数据面污染，不可自恢复，无官方 workaround）
- 状态：本机已修 2 次；**上游未修**（待查，见第 9 节）

---

## 0. 一句话结论

provider 偶尔会吐一个 **`id` 和 `function.name` 双空**的 `tool_calls` chunk。pi **不校验、照原样落盘**，于是往 jsonl 里写进一对 `toolCallId: ""` 的脏数据。此后**每一次**请求都会带上这条 `{role:"tool", tool_call_id:""}`，上游 serde 判定字段缺失 → 400。会话从此报废，只能手改 jsonl。

**这是 pi 的健壮性缺陷，不是用户操作问题，也不是单纯的 provider 问题。**

---

## 1. 症状（用户视角）

会话开着开着，突然每一轮都报同一个错，且**重试无效、重启无效、/compact 也无效**：

```
Error: 400: {"message":"***.BadRequestError: OpenAIException -
{\"error\":{\"message\":\"Invalid JSON data: Failed to deserialize the JSON body
into the target type: messages[130]: missing field `tool_call_id` at line 1
column 193640\",\"type\":\"invalid_request_error\",\"code\":\"json_parse_error\"}},
\"type\":\"invalid_request_error\",\"param\":\"\",\"code\":\"400\"}"
```

关键识别特征：

1. 错误类型是 `json_parse_error` / `Failed to deserialize`，**不是** context 超长、不是限流、不是鉴权
2. 报错里带 `messages[N]: missing field \`tool_call_id\``
3. **`messages[N]` 的下标会变**（本例先后出现过 40 / 290 / 327 / 130），因为压缩会改变窗口位置 —— 别被下标迷惑，它不是新问题，是同一个
4. 触发模型都走 `provider: "cpa"` 网关，见过 `agnes-3.0-flash`、`sensenova-6.8-flash`

---

## 2. 影响范围

| 项 | 情况 |
|---|---|
| 会话是否可继续 | ❌ 不可，除非手改 jsonl |
| 是否会自动恢复 | ❌ 不会。重试 = 重发同一坨毒数据 |
| `/compact` 能否救 | ⚠️ 一般不能。毒数据常落在压缩保留窗口内 |
| 数据丢失 | 只丢那条注定失败的调用，无实质损失 |
| 修复难度 | 低，但需要外部工具（见第 7 节脚本） |

---

## 3. 根因链（四道关口，pi 全放行）

### 3.1 provider 吐畸形 chunk（触发方）

模型/网关输出：

```json
{"tool_calls":[{"id":null,"function":{"name":null,"arguments":"..."}}]}
```

或干脆省略这两个字段。**违反 OpenAI 协议**（`tool_calls[].id` 和 `function.name` 都是必需字段）。

> 说明：会话文件只保存 pi **归一化后**的形态，看不到网关原始字节，因此无法 100% 断定是"没发"还是"发了 null"。但对结论无影响 —— 见 3.2。

### 3.2 pi 流式解析：把空值兜底成空串，不拦截

文件：`dist/bundle/chunks/openai-completions-4IC6AGTR.js`
函数：`ensureToolCallBlock`（升级后 chunk 文件名 hash 会变，按函数名搜）

```js
ensureToolCallBlock = toolCall => {
  let name = toolCall.function?.name ?? toolCall.custom?.name ?? "";
  block = { type:"toolCall", id: toolCall.id || "", name, arguments: {} }
  ...
  !block.name && name && (block.name = name)
```

问题：

- `id: toolCall.id || ""` —— 拿不到 id 就**静默兜底成空串**。注意这个写法本身说明作者知道 id 可能缺失
- `name ?? ""` —— 同理
- 后续 delta 若仍没带来 name，`block.name` 就**永远停在 `""`**
- 全程没有 `if (!id) skip`、没有补 uuid、没有打日志

### 3.3 pi 执行：必然 miss，但仍当作正常 toolResult 落盘

文件：`dist/bundle/chunks/chunk-KSDI5FD4.js`
函数：`prepareToolCall`

```js
let tool = tools.find(t => t.name === toolCall.name);
if (!tool) return { kind:"immediate",
                   result: createErrorToolResult(`Tool ${toolCall.name} not found`),
                   isError:!0 };
```

`name === ""` 必然查不到 → 产出 `"Tool  not found"`（注意双空格，因为插的是空串）。
然后这条 toolResult 带着 **`toolCallId: ""`** 被写进 jsonl。

### 3.4 pi 序列化：无条件输出空串

文件：`dist/bundle/chunks/openai-completions-4IC6AGTR.js`
函数：`convertMessages`

```js
let toolResultMsg = { role:"tool",
                      content: sanitizeSurrogates(toolResultText),
                      tool_call_id: toolMsg.toolCallId };   // ← 没有空值兜底
```

`tool_call_id: ""` 直接上线。Rust/serde 网关把空串当作缺失 → `missing field \`tool_call_id\``。

---

## 4. 为什么"一次故障"被放大成"永久损坏"

这是整个问题最要命的地方，也是判定 pi 有主责的核心理由。

1. 脏数据（空 id 的 toolCall + 空 toolCallId 的 toolResult）被**持久化**进 jsonl
2. 它落在**压缩保留窗口**内。本例压缩记录：

   ```
   "firstKeptEntryId": "b826a211"   → 保留 136 条消息
   ```

3. 之后每次请求都会重建 transcript 并**重新发出**这条 tool 消息
4. 每次都 400，`stopReason: "error"` 的 assistant 消息又会被追加进 jsonl（无害但持续增长）
5. 用户重试 / 重启 / compact 全部无效 → **死锁**

实测核对：按 pi 的转换规则模拟请求，这条毒 toolResult 落在 `messages[129]`；加上压缩摘要偏移即为报错里的 `messages[130]`，**完全对上**。

---

## 5. 责任归属判断

| 责任方 | 过错 | 权重 |
|---|---|---|
| provider / cpa 网关 | 吐出 `id`、`function.name` 双空的 `tool_calls` chunk，违反协议 | **3** |
| **pi** | 把一次瞬时故障**固化成不可恢复的会话状态**，且无自愈路径 | **7** |

### 为什么 pi 占主责

**pi 在其他地方都做了这类兜底，偏偏漏了这一个。** 说明它本来就不信任 provider 输出，这是漏 case 而非做不到：

| 异常场景 | pi 的处理 | 位置 |
|---|---|---|
| 有 toolCall、没有 toolResult | ✅ 自愈，合成 `No result provided` | `transformMessages` → `closePendingToolCalls` |
| assistant `stopReason=error/aborted` | ✅ 发送前丢弃 | `transformMessages` |
| 孤立的 toolResult | ✅ 有专门处理 | `transformMessages` |
| 空 content 的 user 消息 | ✅ 跳过 | `convertMessages` |
| lone surrogate 字符 | ✅ `sanitizeSurrogates` 清洗 | `convertMessages` |
| provider 不认 tool result name | ✅ `requiresToolResultName` compat flag | `detectCompat` |
| **toolCall 的 id/name 为空** | ❌ **原样透传** | — |

pi 有整套 `compat` 矩阵去适配各家怪癖（DeepSeek 的 `reasoning_content`、Zai、Moonshot、NVIDIA、Mistral 的 id 规范化……），**唯独在协议硬要求上不设防**。

尤其讽刺的是：`closePendingToolCalls` 已经证明了正确做法（给没有结果的 call 补合成 result）。**同样的思路套到"空 id"上就能彻底免疫**，代码都不用新写。

---

## 6. 本机复发记录

同一台机器，同一 cwd，**至少 2 次**（用户自述"撞过无数次"，此处只统计到本机可查证的）：

| 会话文件 | 触发模型 | 真 400 次数 | 报错下标 | 处理方式 |
|---|---|---|---|---|
| `2026-11-20T16-55-15-660Z_01a1f9e2-….jsonl` | agnes-3.0-flash | 8 | `messages[40]` | 2026-11-20 用 `.fix-session.js` **补 id**（`call_fix_01a1f9e2_power_supply`） |
| `2026-12-05T16-36-18-156Z_01a24710-….jsonl` | agnes-3.0-flash / agnes/agnes-3.0-flash | 4 | `messages[290]` `[327]` `[130]` | 2026-12-21 14:36 **删除脏条目**（第 1914/1915 行） |
| **同上会话（复发）** | agnes/agnes-3.0-flash | 1 | `messages[170]` | 2026-12-21 15:20 **删除脏条目**（第 1960/1961 行），用 `.fix-tool-call-id.js` |

> 注意：另有 2 个会话（`01a1f9f1`、`01a24955`）grep 到该报错字符串，但那是**对话正文里粘贴/讨论**的内容，不是真 400，别误判。

**结论：不是偶发，是复发性问题。**

关键教训：**修完一次不等于结束。** 复发间隔只有 **44 分钟**（14:36 修 → 15:05 复发），同一个会话、同一个模型。因为根因在 provider 侧没有消失，pi 也没有补丁，所以**只要还在用 `agnes-3.0-flash` 这类模型，就随时可能再来一次**。

触发概率低（4 个会话、2000+ 消息里 3 次），但**一旦命中就是会话报废**，代价严重不对等。

---

## 7. 修复方法与脚本

> **最快路径**：直接用现成脚本 `pi-cwd/20261121/.fix-tool-call-id.js`
>
> ```bash
> cd /data/data/com.example.pi/files/home/pi-cwd/20261121
> /data/data/com.example.pi/files/runtime/bin/node .fix-tool-call-id.js           # dry-run，只报告
> /data/data/com.example.pi/files/runtime/bin/node .fix-tool-call-id.js --apply   # 执行
> ```
>
> 默认扫描全部会话；也可传单个文件路径。**默认 dry-run，不加 `--apply` 不写文件。**
> 修完会自动打印校验结果（空 id 计数、孤立 result、parseErr、链断裂）。

### 7.1 两种修法

| 方式 | 做法 | 优点 | 缺点 |
|---|---|---|---|
| A. 删除脏条目 | 删掉空 id 的 assistant toolCall 行 + 空 toolCallId 的 toolResult 行，重接 `parentId` | 最干净，无信息损失（该调用本就失败） | 需要维护父子链 |
| B. 补合成 id | 给两者同一个 uuid（如 `call_fix_xxx`） | 不动链路结构 | 会留下一条无意义的假调用记录 |

**推荐 A。** 本例用 A。

### 7.2 一键检测（只读，安全）

```bash
cd /data/user/0/com.example.pi/files/home/.pi/agent/sessions/--data-user-0-com.example.pi-files-home-pi-cwd-20261121--
/data/data/com.example.pi/files/runtime/bin/node -e '
const fs=require("fs");
for(const f of fs.readdirSync(".").filter(x=>x.endsWith(".jsonl"))){
  const lines=fs.readFileSync(f,"utf8").split("\n").filter(Boolean);
  let parseErr=0,emptyCall=0,emptyRes=0,calls=new Set(),res=new Set();
  for(const l of lines){
    let o; try{o=JSON.parse(l);}catch(e){parseErr++;continue;}
    const m=o.message||{};
    if(m.role==="assistant") for(const c of (m.content||[]))
      if(c.type==="toolCall"){ c.id&&c.name?calls.add(c.id):emptyCall++; }
    if(m.role==="toolResult"){ m.toolCallId?res.add(m.toolCallId):emptyRes++; }
  }
  console.log(f.slice(0,26),"| parseErr",parseErr,"| 空id调用",emptyCall,
              "| 空id结果",emptyRes,
              "| 孤result",[...res].filter(x=>!calls.has(x)).length,
              "| 孤call",[...calls].filter(x=>!res.has(x)).length);
}'
```

**判读**：`空id调用` 或 `空id结果` **> 0 就是中毒**，必须修。
（`孤call` > 0 是安全的 —— pi 会自动合成 `No result provided`，不用管。）

### 7.3 一键修复（方式 A，本例实际用的）

```bash
cd /data/user/0/com.example.pi/files/home/.pi/agent/sessions/--data-user-0-com.example.pi-files-home-pi-cwd-20261121--
/data/data/com.example.pi/files/runtime/bin/node -e '
const fs=require("fs");
const f="<会话文件名>.jsonl";
const lines=fs.readFileSync(f,"utf8").split("\n");
const out=[]; let removed=0, reparented=0, danglingPid=null, lastId=null;
for(const l of lines){
  if(!l.trim()){ out.push(l); continue; }
  const o=JSON.parse(l); const m=o.message||{};
  const badCall = m.role==="assistant" && (m.content||[]).some(c=>c.type==="toolCall" && (!c.id||!c.name));
  const badRes  = m.role==="toolResult" && !m.toolCallId;
  if(badCall||badRes){ removed++; danglingPid=o.id; continue; }   // 记住被删的 id
  if(danglingPid && o.parentId===danglingPid){
    o.parentId=lastId;                                            // 重接到上一条存活条目
    reparented++; danglingPid=null;
  }
  out.push(JSON.stringify(o)); lastId=o.id;
}
fs.writeFileSync(f, out.join("\n"));
console.log("removed:",removed,"reparented:",reparented);
'
```

> 本脚本已实测：在 `01a1f9e2` 的副本上人为注入一对脏数据 + 一条后继消息，脚本输出 `removed: 2  reparented: 1`，后继消息 `parentId` 正确指向被删条目的前一条。

### 7.4 本例实际执行记录

**第一次（2026-12-21 14:36）**

```
会话：2026-12-05T16-36-18-156Z_01a24710-446b-7046-b635-b73640e8f3ea.jsonl
删除：第 1914 行（空 id/name 的 toolCall）+ 第 1915 行（空 toolCallId 的 toolResult）
重接：第 1916 行 parentId: dc2aa925 → e403ecf4
体积：4396290 → 4394706 字节（-1584 = 正好那两行）
```

**第二次 · 复发（2026-12-21 15:20）**

```
会话：同上（同一文件，44 分钟后再犯）
触发点：2026-12-21T15:05 左右，模型 agnes/agnes-3.0-flash
删除：第 1960 行（toolCall id="" name=""）+ 第 1961 行（toolResultId=""，内容 "Tool  not found"）
重接：第 1962 行 parentId: af83f849 → ade0a1bb
体积：4433203 → 4431592 字节（-1611）
修复后：空id 0 / 空结果 0 / parseErr 0 / 模拟 wire 缺 tool_call_id 0
```

两次都**未做备份**（用户要求）。

### 7.5 修复后验证清单

1. **全会话扫描**：`空id调用 = 0` 且 `空id结果 = 0`（第 7.2 节脚本）
2. **JSON 合法性**：`parseErr = 0`
3. **父子链**：`第 k 行 parentId === 第 k-1 行 id`，但有**两处合法断裂**，别误判：
   - 第 2 行 `parentId: null`（根 `session` 行的第一个子节点）
   - 跟在 `stopReason: error/aborted` 的 assistant 消息之后的那条 user 消息 —— 它会**从更早的节点分支**（因为出错消息本来就不会发给上游）
4. **模拟 wire 请求**：按 pi 规则（丢弃 `stopReason=error/aborted` 的 assistant、跳过空 user、给孤 call 合成 result）重建消息列表，确认 **`role:"tool"` 且 `tool_call_id` 为空的条数 = 0**

本例修复后：129 条 wire message，缺失 `tool_call_id` 的 tool 消息 **0** 条；`chain breaks = 1`（仅根行，正常）。

---

## 8. 建议的上游修法（两处，合计 < 10 行）

### 8.1 流式解析处（根治）—— `ensureToolCallBlock`

```js
// id 缺失时补一个确定性的合成 id，避免空串
const id = toolCall.id || `call_${shortHash(...)}`;
// name 为空的 toolCall 直接丢弃（它注定 Tool not found，没有任何价值）
```

### 8.2 序列化处（兜底）—— `convertMessages`

```js
toolCalls = msg.content
  .filter(isToolCallBlock)
  .filter(tc => tc.id && tc.name);   // ← 一行
```

### 8.3 建议附带

- 加载会话时做一次一致性校验，发现空 id 就**丢弃并在 UI 提示**，而不是静默发出去
- 对 `json_parse_error` 类的 400，考虑「剔除可疑消息后重试一次」的降级路径

**注意**：本机改的是 `dist/` 打包产物，**升级即被覆盖**。要么提上游，要么在升级后重打补丁。

---

## 9. 待查清单（给后来人）

> 用户明确表示**这次不查 issue**，但要求把该查的东西写清楚。以下按优先级排列。

### 9.1 先确认上游有没有人提过

- [ ] 搜 `@earendil-works/pi-coding-agent` 仓库 issue，关键词建议：
  - `tool_call_id`
  - `missing field tool_call_id`
  - `Invalid JSON data`
  - `empty tool call id`
  - `toolCall id missing`
  - `json_parse_error`
  - `Tool  not found`（双空格）
  - `agnes` / `cpa`（provider 相关）
- [ ] 搜讨论区 / Discord / 更新日志，看 1.6.0 之后有没有相关 fix
- [ ] 检查 `transformMessages` 的 `closePendingToolCalls` 是否在更高版本补了「空 id」分支

### 9.2 如果没人提 → 提 issue 时要带的材料

- [ ] pi-coding-agent 版本：**1.6.0**（pi-web 0.18.0）
- [ ] provider：`cpa`，模型 `agnes-3.0-flash` / `sensenova-6.8-flash`
- [ ] 触发场景：**超长 `arguments`**（本例是一次近 900 字符的 `bash` 命令），怀疑与网关截断有关
- [ ] 脏数据原文（见附录 A）
- [ ] 400 原文（见附录 B）
- [ ] 复现思路：手工在 jsonl 里构造一条 `{"role":"assistant","content":[{"type":"toolCall","id":"","name":""}]}` + 一条 `{"role":"toolResult","toolCallId":""}`，重开会话即复现
- [ ] 代码定位（按函数名搜，不按 chunk hash）：
  - `ensureToolCallBlock` @ `chunks/openai-completions-*.js`
  - `prepareToolCall` @ `chunks/chunk-*.js`
  - `convertMessages` @ `chunks/openai-completions-*.js`
  - `transformMessages` @ `chunks/chunk-*.js`

### 9.3 还要确认的疑问

- [ ] 到底是网关没发 id/name，还是发了 `null`？需要抓网关原始 SSE 字节才能定论
- [ ] 是否只有 `cpa` 网关会这样？其他 provider 有无同类报告
- [ ] 是否与 `arguments` 过长 / 流式截断有关？（本例 arguments 约 900 字符，属于长命令但不算极端）
- [ ] 别的机器（PC 上的 pi）是否也中过招？**需检查 PC 侧 `~/.pi/agent/sessions/*/`**

---

## 附录 A：脏数据原文（本例，已删除）

```json
{"type":"message","id":"f950889a","parentId":"e403ecf4","timestamp":"2026-12-21T06:27:33.586Z",
 "message":{"role":"assistant","content":[{"type":"toolCall","id":"","name":"",
 "arguments":{"command":"cd /data/user/0/com.example.pi/files/home/pi-cwd/20261121 && R=/data/data/com.example.pi/rt\n# apk 要 /var/lib/apk 里的 db 文件（world 等），补上\nmkdir -p $R/var/lib/apk\n...（约 900 字符的 bash 命令）"}}],
 "api":"openai-completions","provider":"cpa","model":"agnes/agnes-3.0-flash", ...}}
```

```json
{"type":"message","id":"dc2aa925","parentId":"f950889a","timestamp":"2026-12-21T06:27:33.588Z",
 "message":{"role":"toolResult","toolCallId":"","toolName":"",
 "content":[{"type":"text","text":"Tool  not found"}],"details":{},"isError":true,
 "timestamp":1797834453588}}
```

注意 `"toolCallId":""` 与 `"toolName":""` 同时为空，且 toolResult 内容是 `"Tool  not found"`（**双空格**，因为 name 插的是空串）。

## 附录 B：400 报错原文（本例最后一次）

```json
{"type":"message","id":"615e9fe8","parentId":"d30950b4",
 "message":{"role":"assistant","content":[],"api":"openai-completions","provider":"cpa",
 "model":"agnes/agnes-3.0-flash",
 "usage":{"input":0,"output":0,"cacheRead":0,"cacheWrite":0,"totalTokens":0,"cost":{"input":0,"output":0,"cacheRead":0,"cacheWrite":0,"total":0}},
 "stopReason":"error","timestamp":1797834453631,
 "errorMessage":"400: {\"message\":\"***.BadRequestError: OpenAIException - {\\\"error\\\":{\\\"message\\\":\\\"Invalid JSON data: Failed to deserialize the JSON body into the target type: messages[130]: missing field `tool_call_id` at line 1 column 193640\\\",\\\"type\\\":\\\"invalid_request_error\\\",\\\"code\\\":\\\"json_parse_error\\\"}}\",\"type\":\"invalid_request_error\",\"param\":\"\",\"code\":\"400\"}",
 "durationMs":846,"thinkingLevel":"off"}}
```

## 附录 C：本机会话目录

```
/data/user/0/com.example.pi/files/home/.pi/agent/sessions/--data-user-0-com.example.pi-files-home-pi-cwd-20261121--/
```

（目录名 = cwd 的路径转义。换 cwd 就会换目录，**排查时要覆盖所有子目录**。）
