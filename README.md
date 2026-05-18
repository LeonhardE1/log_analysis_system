# 分布式日志分析系统

基于 C++ 实现的日志搜索服务，支持多关键词全文检索、TF-IDF 相关性排序、级别过滤与分页，并提供内置 Web 界面。

---

## 目录

- [项目概览](#项目概览)
- [系统架构](#系统架构)
- [模块详解](#模块详解)
  - [LogParser — 日志解析](#logparser--日志解析)
  - [ThreadPool — 线程池](#threadpool--线程池)
  - [InvertedIndex — 倒排索引与 TF-IDF](#invertedindex--倒排索引与-tf-idf)
  - [main.cpp — 主程序与 HTTP 服务](#maincpp--主程序与-http-服务)
  - [前端 — Web 搜索界面](#前端--web-搜索界面)
- [数据流说明](#数据流说明)
- [TF-IDF 相关度解释](#tf-idf-相关度解释)
- [API 接口文档](#api-接口文档)
- [配置说明](#配置说明)
- [日志格式规范](#日志格式规范)
- [目录结构](#目录结构)
- [构建与运行](#构建与运行)

---

## 项目概览

本项目模拟一个轻量级的**分布式日志分析系统**后端服务。程序启动时读取日志文件，用线程池并发建立**倒排索引**，随后启动 HTTP 服务，浏览器访问即可进行关键词搜索，结果按 **TF-IDF 相关度**降序展示。

**核心特性：**

| 特性 | 说明 |
|------|------|
| 多关键词搜索 | 多个关键词取 AND 交集，所有词均命中才返回 |
| TF-IDF 排序 | 越稀有的词得分越高，结果更精准 |
| 级别过滤 | 支持 ERROR / WARN / INFO / DEBUG 过滤 |
| 分页展示 | 默认每页 20 条，支持翻页 |
| 日志详情弹窗 | 点击条目弹出完整字段展示 |
| 并发索引构建 | 线程池多线程解析日志，加速建索引 |
| 外部配置 | `config.json` 覆盖端口、路径等，无需重新编译 |

---

## 系统架构

```
┌─────────────────────────────────────────────────────┐
│                     程序启动                         │
│                                                     │
│  1. 读取 config.json（可选，覆盖默认配置）            │
│  2. 打开日志文件，逐行读取                            │
│  3. ThreadPool 并发解析每行日志                       │
│     ├─ LogParser::parseLine() 提取字段               │
│     ├─ InvertedIndex::addLog() 写入倒排索引           │
│     └─ logStore[id] = log  写入正排存储               │
│  4. 所有任务完成后，启动 httplib HTTP 服务            │
└─────────────────────────────────────────────────────┘
         │
         ▼ 运行期（持续监听）
┌─────────────────────────────────────────────────────┐
│                   HTTP 服务层                        │
│                                                     │
│  GET /              返回 index.html 页面             │
│  GET /static/style.css  返回 CSS 样式文件            │
│  GET /static/app.js     返回 JS 脚本文件             │
│  GET /search?word=...   全文搜索接口                 │
│  GET /log?id=...        日志详情接口                 │
└─────────────────────────────────────────────────────┘
         │
         ▼ 浏览器访问
┌─────────────────────────────────────────────────────┐
│                  前端 Web 界面                       │
│                                                     │
│  输入关键词 → 调用 /search → 渲染结果列表            │
│  点击条目   → 调用 /log   → 弹窗展示详情             │
└─────────────────────────────────────────────────────┘
```

---

## 模块详解

### LogParser — 日志解析

**文件：** `LogParser.h` / `LogParser.cpp`

负责将日志文件的**每一行文本**解析为结构化的 `Log` 对象。

```cpp
struct Log {
    int id;            // 行号，程序内自动分配（从 1 开始）
    std::string time;  // 时间戳，如 "2026-03-19 01:51:12"
    std::string level; // 日志级别：ERROR / WARN / INFO / DEBUG
    std::string content; // 日志正文内容
};
```

**解析逻辑（按固定偏移量）：**

日志格式固定为 `YYYY-MM-DD HH:MM:SS LEVEL content`，长度固定，因此采用位置截取而非逐词猜测：

```
2026-03-19 01:51:12 ERROR database timeout
├─────────────────┤ ├───┤ ├─────────────┤
      19 字符        LEVEL    content
   substr(0, 19)   find(' ')  substr(levelEnd+1)
```

- `time`    → `line.substr(0, 19)`
- `level`   → 第 20 位起到下一个空格
- `content` → level 后的全部剩余内容

---

### ThreadPool — 线程池

**文件：** `ThreadPool.h` / `ThreadPool.cpp`

实现**生产者-消费者**模型的通用线程池，用于并发解析日志文件。

**核心机制：**

```
主线程（生产者）          工作线程（消费者）
     │                        │
enqueue(task) ──→ tasks队列 ←── condition.wait()
     │          (mutex保护)      │
     └─ notify_one() ──────────→ 唤醒，取任务，执行
```

| 组件 | 作用 |
|------|------|
| `workers` | 固定数量的工作线程（由 `thread_count` 配置） |
| `tasks` | 任务队列，存放待执行的 `std::function<void()>` |
| `queueMutex` | 保护任务队列的互斥锁 |
| `condition` | 条件变量，任务入队时唤醒空闲线程 |
| `stop` | 析构标志，置为 true 后所有线程处理完剩余任务再退出 |

**线程安全：** 主线程 enqueue 与工作线程 dequeue 通过 `std::unique_lock<std::mutex>` 互斥，析构时调用 `condition.notify_all()` + `join()` 确保所有任务完成。

---

### InvertedIndex — 倒排索引与 TF-IDF

**文件：** `InvertedIndex.h` / `InvertedIndex.cpp`

项目的**核心搜索引擎**，维护一张词 → 日志ID列表的映射表，并基于 TF-IDF 对结果排序。

#### 数据结构

```
index（倒排索引）:
  "error"    → [1, 6, 9, 13, ...]
  "database" → [1, 6, 19, 27, 30, 31, 38, ...]
  "timeout"  → [1, 9, 19, 27, ...]
  "leak"     → [35]

logStore（正排存储，在 main.cpp 中维护）:
  1  → { time:"2026-03-19 01:51:12", level:"ERROR", content:"database timeout" }
  2  → { time:"2026-03-19 01:51:12", level:"INFO",  content:"login success" }
  ...
```

#### TF-IDF 评分

> **分数越高 = 这条日志越符合搜索词**

| 概念 | 含义 | 本项目实现 |
|------|------|-----------|
| TF（词频） | 词在当前文档中出现的次数 | 每条日志中同一词只计一次，TF 恒为 1 |
| IDF（逆文档频率） | 词在所有文档中越稀有，价值越高 | `log(总文档数 N / 含该词的文档数 df)` |
| score | TF × IDF | 因 TF=1，score = IDF |

**示例（共 39 条日志）：**

```
搜索 "database"（出现在 8 条日志中）：score = log(39/8) ≈ 1.58
搜索 "leak"    （仅出现在 1 条日志中）：score = log(39/1) ≈ 3.66
```

因此搜索稀有词得分更高，结果更靠前。

#### 多关键词搜索（AND 交集）

`searchMulti()` 的三步流程：

```
输入：["database", "timeout"]

1. 分别查倒排索引：
   database → [1, 6, 19, 27, 30, 31, 38]
   timeout  → [1, 9, 19, 27]

2. 取交集（AND 语义）：
   [1, 19, 27]

3. 对交集中每条日志求各词分数之和：
   日志#1  → score(database) + score(timeout)
   日志#19 → score(database) + score(timeout)
   日志#27 → score(database) + score(timeout)
   按总分降序返回
```

#### 并发安全

使用 `std::shared_mutex`（读写锁）：
- `addLog()` 写入索引 → **独占写锁** `unique_lock`
- `search() / searchMulti()` 读取索引 → **共享读锁** `shared_lock`（允许多线程同时读）

---

### main.cpp — 主程序与 HTTP 服务

**启动流程：**

```cpp
1. SetConsoleOutputCP(CP_UTF8)    // 控制台支持中文输出
2. loadConfig("config.json", cfg) // 加载外部配置
3. 打开日志文件
4. ThreadPool 并发建索引（解析 + 写倒排 + 写正排）
5. httplib::Server 注册路由并监听
```

**HTTP 路由汇总：**

| 路由 | 方法 | 作用 |
|------|------|------|
| `/` | GET | 返回 `index.html` 主页 |
| `/static/style.css` | GET | 返回 CSS 样式文件 |
| `/static/app.js` | GET | 返回 JS 脚本文件 |
| `/search` | GET | 搜索接口，见下方 API 文档 |
| `/log` | GET | 日志详情接口，见下方 API 文档 |

**查询参数解析（`parseQuery`）：**

`/search?word=level:ERROR database timeout` 会被解析为：
- `levelFilter = "ERROR"`
- `keywords = ["database", "timeout"]`

---

### 前端 — Web 搜索界面

**文件：** `static/index.html` / `static/style.css` / `static/app.js`

纯原生 HTML + CSS + JavaScript，无任何第三方依赖，由后端 HTTP 服务直接托管。

**功能模块：**

| 模块 | 说明 |
|------|------|
| 搜索框 | 输入关键词，回车或点击按钮触发搜索 |
| 级别筛选 | 点击 ERROR / WARN / INFO / DEBUG 按钮过滤，支持清除 |
| 结果列表 | 展示日志ID、时间、级别徽章、相关度分数 |
| 分页控件 | 超过 20 条时显示上一页/下一页/页码 |
| 详情弹窗 | 点击任意日志条目弹窗展示完整字段，ESC 或点击遮罩关闭 |

**前端搜索流程：**

```
用户输入 "database" + 选择 ERROR 级别过滤
         ↓
queryWord = "level:ERROR database"
         ↓
GET /search?word=level%3AERROR%20database&page=1&size=20
         ↓
后端返回 JSON：{ code:0, total:N, data:[...] }
         ↓
renderResults() 渲染卡片列表
renderPagination() 渲染翻页控件
```

---

## 数据流说明

### 索引构建阶段（启动时）

```
test.log 文件
    │ getline() 逐行读取
    ▼
ThreadPool::enqueue(task)     ← 主线程投递任务
    │
    ▼（工作线程执行）
LogParser::parseLine(line)    → Log { id, time, level, content }
    │
    ├─ InvertedIndex::addLog(id, level+" "+content)
    │       写入 index["word"] → [id, ...]
    │
    └─ logStore[id] = log
            正排存储，用于返回完整日志信息
```

### 搜索阶段（运行期）

```
HTTP 请求 /search?word=database+timeout
    │
    ▼
parseQuery()  →  keywords=["database","timeout"], levelFilter=""
    │
    ▼
InvertedIndex::searchMulti(keywords)
    │  1. 各词查倒排索引
    │  2. 取 log_id 交集
    │  3. 累加 TF-IDF 分数，降序排列
    ▼
遍历结果，查 logStore 拼完整字段
    │  按 levelFilter 过滤（如有）
    ▼
分页切割  →  JSON 响应返回前端
```

---

## TF-IDF 相关度解释

相关度分数展示在每条搜索结果上（如 `相关度：3.66`），含义如下：

- **分数高** → 搜索词在整个日志库中很**稀有**，命中这条日志意味着它与搜索词**高度相关**
- **分数低** → 搜索词非常普遍，几乎每条日志都包含，区分度低

**直觉示例：**

```
搜索 "database"（39 条日志中 8 条包含）
→ 相关度 ≈ 1.58   （普通词，区分度低）

搜索 "leak"（39 条日志中仅 1 条包含）
→ 相关度 ≈ 3.66   （稀有词，区分度高）

搜索 "database leak"（多词求和）
→ 相关度 ≈ 1.58 + 3.66 = 5.24  （稀有词拉高了总分）
```

---

## API 接口文档

### 搜索接口

```
GET /search
```

**请求参数：**

| 参数 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `word` | string | 是 | 搜索关键词，多词空格分隔；可含 `level:ERROR` 前缀过滤级别 |
| `page` | int | 否 | 页码，默认 1 |
| `size` | int | 否 | 每页条数，默认 20，最大 200 |

**请求示例：**

```
GET /search?word=database+timeout&page=1&size=20
GET /search?word=level%3AERROR+database&page=1&size=10
```

**响应示例：**

```json
{
  "code": 0,
  "total": 3,
  "page": 1,
  "size": 20,
  "data": [
    {
      "id": 1,
      "time": "2026-03-19 01:51:12",
      "level": "ERROR",
      "content": "database timeout",
      "score": 3.16
    }
  ]
}
```

---

### 详情接口

```
GET /log?id={id}
```

**请求参数：**

| 参数 | 类型 | 必填 | 说明 |
|------|------|------|------|
| `id` | int | 是 | 日志ID（即文件中的行号） |

**响应示例：**

```json
{
  "code": 0,
  "id": 1,
  "time": "2026-03-19 01:51:12",
  "level": "ERROR",
  "content": "database timeout"
}
```

**错误响应：**

```json
{ "code": 1, "error": "not found" }
```

---

## 配置说明

项目根目录下的 `config.json` 用于覆盖默认配置，不存在时程序使用代码内置默认值正常运行。

```json
{
    "port":         8080,
    "host":         "0.0.0.0",
    "thread_count": 4,
    "log_path":     "logs/test.log",
    "static_path":  "static/index.html",
    "css_path":     "static/style.css",
    "js_path":      "static/app.js"
}
```

| 字段 | 默认值 | 说明 |
|------|--------|------|
| `port` | 8080 | HTTP 监听端口 |
| `host` | 0.0.0.0 | 监听地址（0.0.0.0 表示接受所有网卡） |
| `thread_count` | 4 | 索引构建线程数 |
| `log_path` | logs/test.log | 日志文件路径（相对于可执行文件目录） |
| `static_path` | static/index.html | 主页 HTML 文件路径 |
| `css_path` | static/style.css | CSS 样式文件路径 |
| `js_path` | static/app.js | JS 脚本文件路径 |

---

## 日志格式规范

每行固定格式如下，字段间以单个空格分隔：

```
YYYY-MM-DD HH:MM:SS LEVEL content
```

**示例：**

```
2026-03-19 01:51:12 ERROR database timeout
2026-04-07 09:15:32 WARN  disk usage 85 percent
2026-04-08 08:15:55 ERROR memory leak detected heap growing
```

| 字段 | 格式 | 说明 |
|------|------|------|
| 日期 | `YYYY-MM-DD` | 固定 10 字符 |
| 时间 | `HH:MM:SS` | 固定 8 字符，与日期合计 19 字符 |
| 级别 | `ERROR` / `WARN` / `INFO` / `DEBUG` | 全大写 |
| 内容 | 任意文本 | 可含空格，支持多词 |

> **注意：** 时间戳长度固定为 19 字符，LogParser 按此偏移量截取，格式不符的行将被视为无效行（content 整行保留，time 和 level 为空）。

---

## 目录结构

```
Distributed_log_analysis_system/
├── main.cpp                  # 主程序：配置加载、索引构建、HTTP 服务
├── LogParser.h / .cpp        # 日志行解析模块
├── ThreadPool.h / .cpp       # 线程池实现
├── InvertedIndex.h / .cpp    # 倒排索引与 TF-IDF 搜索引擎
│
├── include/
│   ├── httplib.h             # cpp-httplib 单头文件 HTTP 库
│   └── nlohmann/json.hpp     # nlohmann/json 单头文件 JSON 库
│
├── static/
│   ├── index.html            # 前端主页（HTML 结构）
│   ├── style.css             # 前端样式
│   └── app.js                # 前端交互逻辑
│
├── Logs/
│   └── test.log              # 示例日志文件（39 条）
│
├── config.json               # 外部配置文件（可选）
└── README.md                 # 本文档
```

---

## 构建与运行

### 环境要求

- Windows 10/11（代码中使用了 `<windows.h>`）
- Visual Studio 2022（C++17 或以上）

### 构建步骤

1. 用 Visual Studio 打开 `Distributed_log_analysis_system.sln`
2. 选择 `x64 | Release`（或 Debug）配置
3. 按 `Ctrl+Shift+B` 编译

### 运行

编译成功后，在 `x64/Release/`（或 Debug）目录下找到 `Distributed_log_analysis_system.exe`，在**项目根目录**下运行（确保 `config.json`、`Logs/`、`static/` 相对路径正确）：

```bash
cd d:\S_FILE\VS2022_FILE\Distributed_log_analysis_system
.\x64\Release\Distributed_log_analysis_system.exe
```

启动后控制台输出：

```
Config loaded: port=8080, threads=4, log_path=logs/test.log
Log processing done. Starting Web service...
Server listening on 0.0.0.0:8080
```

打开浏览器访问：

```
http://localhost:8080
```

### 搜索示例

| 输入 | 含义 |
|------|------|
| `error` | 搜索所有包含 "error" 的日志 |
| `database timeout` | 同时包含 "database" 和 "timeout" 的日志 |
| `memory leak` | 同时包含 "memory" 和 "leak" 的日志（相关度高） |
| `level:ERROR database` | ERROR 级别中包含 "database" 的日志 |

也可在界面上点击级别按钮（ERROR/WARN/INFO/DEBUG）进行过滤，与关键词搜索联动。

---

## Linux 交叉编译与运行

本项目支持在 Windows 上开发，在 Linux（Ubuntu）上编译运行。

### 环境要求

- VMware Workstation Player / Fusion（虚拟机）
- Ubuntu 24.04 LTS（或其它 Linux 发行版）
- g++ 编译器（支持 C++17）

### 安装编译工具

```bash
sudo apt update
sudo apt install build-essential -y
```

`build-essential` 包含 `gcc`、`g++`、`make` 等常用编译工具。

验证安装：

```bash
g++ --version
```

### 需要传输到 Linux 的文件

将以下文件从 Windows 复制到 Linux 项目目录：

```
# 源代码
main.cpp
LogParser.h / LogParser.cpp
ThreadPool.h / ThreadPool.cpp
InvertedIndex.h / InvertedIndex.cpp

# 第三方头文件
include/httplib.h
include/nlohmann/json.hpp

# 资源文件
Logs/test.log          ← 注意：Linux 文件系统大小写敏感，目录名必须为小写 "logs"
static/index.html
static/style.css
static/app.js

# 配置文件
config.json
```

> ⚠️ **重要：** Linux 文件系统默认大小写敏感。确保 `logs` 目录名为**小写**，否则程序会报 `Failed to open logs/test.log`。

### 编译

进入项目目录后执行：

```bash
g++ -std=c++17 main.cpp LogParser.cpp InvertedIndex.cpp ThreadPool.cpp \
    -Iinclude -lpthread -o log_server
```

编译参数说明：

| 参数 | 说明 |
|------|------|
| `-std=c++17` | 使用 C++17 标准 |
| `-Iinclude` | 指定头文件搜索路径 |
| `-lpthread` | 链接 POSIX 线程库 |
| `-o log_server` | 输出可执行文件名 |

编译成功后会生成 `log_server` 可执行文件。

### 运行

```bash
./log_server
```

启动后控制台输出：

```
Config loaded: port=8080, threads=4, log_path=logs/test.log
Log processing done. Starting Web service...
Server listening on 0.0.0.0:8080
```

然后在浏览器中访问（如果使用 VMware NAT 网络模式）：

```
http://127.0.0.1:8080
```

或查看虚拟机 IP 后远程访问：

```bash
hostname -I    # 查看虚拟机 IP
# 然后在宿主机的浏览器访问 http://<虚拟机IP>:8080
```

### 停止程序

在运行程序的终端按 `Ctrl + C` 即可直接终止。

其它方法：

```bash
# 查找进程
ps aux | grep log_server

# 杀掉指定进程
kill <PID>

# 强制杀掉
kill -9 <PID>
```

### Windows 与 Linux 的差异

| 差异点 | Windows | Linux |
|--------|---------|-------|
| 文件系统大小写 | 不敏感（`Logs/` = `logs/`） | **敏感**（必须完全匹配） |
| 编译器 | MSVC（Visual Studio） | g++ |
| 线程库 | Windows API（自动链接） | `-lpthread` |
| 控制台编码 | `SetConsoleOutputCP(CP_UTF8)` | 无需额外设置 |
| 可执行文件扩展名 | `.exe` | 无扩展名（约定俗成） |

---

*文档版本：2026-05-12*

