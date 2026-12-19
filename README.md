# 学生成绩管理系统（C 语言）

纯 C99 实现的控制台学生成绩管理系统。不依赖任何第三方库，可在 Windows 和 Linux 上编译运行。

- **基础功能**：学生增删改查、分页浏览、多种排序、统计总表、分数段分布、班级对比、相关性矩阵
- **学习分析**：个人画像（排名、强弱项、成绩趋势）、风险预警名单、学习行为与成绩的关系、早期预警回测
- **真实数据**：内置 UCI Student Performance 数据集导入器（葡萄牙两所中学的真实成绩，CC BY 4.0）
- **AI 分析**：通过 OpenAI 兼容接口调用 DeepSeek / OpenAI / Gemini 等大模型；没有 Key 或没有网络时自动改用本地规则分析
- **可视化**：彩色控制台表格与条形图，一键导出单文件 HTML 报告
- **网页界面**：C 程序内置小型网页服务器，在浏览器里录入、修改、删除、搜索学生，修改自动保存

## 目录结构

```
src/            源码（12 个模块，见下表）
web/index.html  网页界面源文件（由 tools/embed_html.py 转成 src/web_page.c）
tests/          单元测试 test_all.c、UCI 格式样例、模拟 API 服务器
data/demo.csv   演示数据（随机生成，姓名均为虚构）
config/         配置文件示例 sms.conf.example
tools/          生成演示数据 / 格式样例的 Python 小工具（可选）
docs/           示例 HTML 报告 sample_report.html 与界面截图 screenshots/
Makefile        Linux / MinGW 构建
CMakeLists.txt  Visual Studio / CLion 构建
build.bat       Windows 一键编译（MinGW）
```

| 模块 | 职责 |
| --- | --- |
| main.c | 程序入口、菜单与交互流程、命令行批处理 |
| ui.c | 控制台界面：颜色、中文对齐表格、条形图、输入校验 |
| student.c | 数据结构、增删改查、排序、排名、课程管理 |
| storage.c | CSV 读写（备份 + 原子替换）、UCI 数据导入、排名导出 |
| stats.c | 均值 / 中位数 / 标准差、分数段、皮尔逊相关、线性回归、班级统计 |
| analysis.c | 个人画像、风险评分、行为分组、早期预警回测、文字报告 |
| ai_client.c | 大模型接口调用（curl）、提示词构造、错误处理 |
| json.c | 最小 JSON：字符串转义、按路径取值、\uXXXX 解码 |
| report.c | HTML 可视化报告 |
| web.c | 内置网页服务器：网页界面与增删改查接口（web_page.c 为自动生成的网页内容） |
| config.c | sms.conf 配置读写 |
| util.c | 动态字符串、UTF-8 显示宽度、中文路径文件操作 |

## 编译

**Windows（MinGW-w64 / Dev-C++ 自带的 gcc）**：双击 `build.bat`，生成 `sms.exe` 和单元测试程序。
也可以在命令行手动编译：

```
gcc -std=c99 -O2 -o sms.exe src\util.c src\student.c src\storage.c src\stats.c src\analysis.c src\json.c src\config.c src\ai_client.c src\report.c src\ui.c src\main.c
```

**Visual Studio / CLion**：用 CMake 打开项目文件夹即可。CMakeLists 已加入 `/utf-8`，否则 MSVC 会把中文字符串编译成乱码。

```
cmake -B build
cmake --build build --config Release
```

**Dev-C++ / Code::Blocks 新建工程**：把 `src` 下所有 `.c` 文件加入工程，编译选项加 `-std=c99`。

**Linux / macOS**：

```
make          # 生成 ./sms
make test     # 运行 115 项单元测试
```

## 运行

```
sms                      # 打开默认数据 data/demo.csv，进入菜单
sms 我的成绩.csv          # 打开指定文件
sms --help               # 查看批处理选项
sms --web                # 直接启动网页界面
```

Windows 下也可以直接双击项目根目录的 `RUN.cmd`：它会用 `data\demo.csv` 启动程序；如果还没有 `sms.exe`，会先调用 `build.bat` 自动编译。

## 网页界面（录入数据更方便）

在主菜单选择 `8`，或运行 `sms --web`，程序会启动一个只供本机访问的网页服务器，并自动打开浏览器（地址 http://127.0.0.1:8080/ ，端口被占用时自动往后换）。

- 表格列出全部学生，支持按姓名或学号搜索
- “添加学生”“修改”弹出表单录入，成绩超出范围、学号重复等会直接提示
- “删除”需要确认；“添加课程”可以给数据集增加新的科目
- 每次修改立即自动保存到 CSV（保存前自动备份为 .bak）
- “查看分析报告”打开与菜单导出相同的 HTML 报告
- 点击“退出网页界面”回到命令行菜单；直接关闭命令行窗口也不会丢数据

修改网页界面时编辑 `web/index.html`，然后运行 `python3 tools/embed_html.py` 重新生成 `src/web_page.c` 再编译。

Windows 下推荐在 Windows Terminal 中运行。若表格错位，可在“设置”里打开 ASCII 线条模式，或使用 `--ascii` 参数。

## 在真实数据上运行

1. 打开 <https://archive.ics.uci.edu/dataset/320/student+performance>，下载并解压，得到 `student-mat.csv`（数学，395 人）和 `student-por.csv`（葡萄牙语，649 人）。
2. 在菜单“数据导入导出 → 导入 UCI 真实数据集”中输入文件路径，或使用命令行：

```
sms --import-uci student-mat.csv --save data/uci_mat.csv --summary --report uci_report.html
```

导入规则：G1、G2、G3 是同一门课的三次考试（满分 20）。及格线取 10 分，与原论文的二分类标准一致；优秀线取 16 分。数据集是匿名的，学号由“学校代码 + 序号”生成（如 GP001）。缺勤、每周学习时长、历史挂科三列也会一并导入，用于学习行为分析。

数据集引用：P. Cortez and A. Silva. *Using Data Mining to Predict Secondary School Student Performance*. FUBUTEC 2008.

## 数据文件格式

UTF-8 CSV，可以直接用 Excel 打开和编辑（程序保存时带 BOM，Excel 能正确识别中文）：

```
#meta,full_mark=100,pass_ratio=0.6,excellent_ratio=0.9,temporal=0,source=说明文字
学号,姓名,性别,班级,缺勤,学习时长等级,历史挂科,高等数学,C语言程序设计,大学英语
2024001,张三,男,计科1班,2,3,0,88,92,75
```

- 只有“学号”和“姓名”是必需列，其余列可省略；空单元格表示缺失。
- 固定列以外的列都视为课程，最多 12 门。
- `#meta` 行可省略，默认满分 100、及格 60%、优秀 90%。`temporal=1` 表示各列是同一门课按时间先后的多次考试，此时会计算成绩趋势并做早期预警回测。
- 学习时长等级沿用 UCI 定义：1 = 少于 2 小时，2 = 2~5 小时，3 = 5~10 小时，4 = 10 小时以上。

## 接入大模型

程序通过系统自带的 `curl` 调用 OpenAI 兼容的 Chat Completions 接口。Windows 10/11 已经自带 curl，无需另外安装。

1. 在服务商的开发者平台申请 API Key。API 通常在开发者平台单独计费或申领额度，和网页版会员不是一回事，具体以服务商说明为准。
2. Windows 用户使用默认 DeepSeek 接口时，双击项目根目录的 `3-SETUP-DEEPSEEK.cmd`，也可在 source 目录运行 `sms.exe --setup-deepseek`。密钥隐藏输入，测试成功后存入当前用户的 Windows 凭据管理器（StudentGradeSystem/DeepSeek）。更换密钥时再次运行即可。环境变量和配置文件中的密钥优先于该凭据。命令行选 5 → 5 可测试连接，网页可在“AI 整体分析”里测试连接。
   
   也可以设置环境变量（默认使用 DeepSeek）：

```
Windows：setx DEEPSEEK_API_KEY "你的Key"    （设置后重新打开命令行窗口）
Linux：  export DEEPSEEK_API_KEY="你的Key"
```

3. 在菜单“AI 智能分析 → AI 设置”中可以切换到 OpenAI、Gemini，或任何 OpenAI 兼容服务（通义千问、Kimi、本地 Ollama 等）。设置保存在 `sms.conf` 中，模型名请以服务商文档为准。

| 服务商 | 接口地址 | 环境变量 | 预设模型 |
| --- | --- | --- | --- |
| DeepSeek | https://api.deepseek.com/chat/completions | DEEPSEEK_API_KEY | deepseek-flash |
| OpenAI | https://api.openai.com/v1/chat/completions | OPENAI_API_KEY | chat-latest |
| Gemini | https://generativelanguage.googleapis.com/v1beta/openai/chat/completions | GEMINI_API_KEY | gemini-3.8-flash |

隐私设计：默认只发送匿名的成绩与统计数据，不发送学号和姓名；整体分析只发送统计摘要。Windows 通过管道把请求头传给 curl，其他系统使用临时请求头文件，用完立即删除。网页单人分析始终隐藏姓名和学号。网页整体分析结果会写入当前网页会话的报告，修改数据或关闭网页服务后清除。

没有 Key 时的测试方法：运行 `python3 tests/mock_api_server.py 18080`，把 `api_url` 改成 `http://127.0.0.1:18080/v1/chat/completions`，并设置环境变量 `DEEPSEEK_API_KEY=test-key-123`。

## 测试

- `make test`：115 项单元测试，覆盖 UTF-8、CSV、JSON、统计、增删改查、存取往返、UCI 导入、风险评分、配置读写、网页表单解析。
- `tests/uci_format_sample.csv`：与 UCI 原始文件格式相同的 30 行样例，数值为构造的测试值，不是真实记录。
- `tests/mock_api_server.py`：本地模拟接口，可测试正常回答、401、超时、断网等情况。
