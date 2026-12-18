<div align="center">

# ✦ InkStudio

**纯血 C++20 / Direct2D 打造的极速 Windows 教学手写白板**

*1.6 MB 单文件 · 零锯齿压感手感 · 81 项自定义快捷键 · 原生手写 Agent & 逐笔回放 · 本机无端口 MCP*

[![Platform](https://img.shields.io/badge/Platform-Windows%2010%2F11%20x64-5B35C6?style=flat-square&logo=windows)](https://github.com/orangelvcn/InkStudio/releases)
[![Language](https://img.shields.io/badge/C%2B%2B-20%20%7C%20Direct2D-08AF92?style=flat-square)](./src)
[![Size](https://img.shields.io/badge/Single%20EXE-~1.6%20MB-7954D8?style=flat-square)](https://github.com/orangelvcn/InkStudio/releases)
[![MCP](https://img.shields.io/badge/MCP-Portless%20Stdio-0EA5E9?style=flat-square)](./docs/Agent.md)
[![License](https://img.shields.io/badge/License-MIT-F59E0B?style=flat-square)](./LICENSE)
[![Build](https://github.com/orangelvcn/InkStudio/actions/workflows/build.yml/badge.svg)](https://github.com/orangelvcn/InkStudio/actions/workflows/build.yml)

[⬇ 下载最新成品 (Releases)](https://github.com/orangelvcn/InkStudio/releases) · [📖 完整使用说明](./使用说明.md) · [🤖 Agent 与 MCP 指南](./docs/Agent.md) · [🛠 从源码构建](#从源码构建)

</div>

---

**InkStudio** 是一款专为**线上家教、网课直播与 PDF 讲义批注**设计的原生 Windows 手写白板。老师可以用数位笔丝滑板书、给学生投送零干扰纯净画面、在私人层保留演算草稿，还可以让原生手写 Agent 备课落笔并在课上**逐笔 / 按步骤回放演示**。

> **纯粹离线、零登录、零订阅**：书写、PDF 讲义批注、双窗投屏、逐笔回放、本地数学绘图均**完全离线可用**；AI 解题、手写答题与本机 MCP 均为按需授权开启，密钥由 Windows DPAPI 本机加密保存。

<p align="center">
  <img src="./docs/welcome.png" alt="首次启动时的四页插图新手引导" width="760" />
</p>

---

## ✨ 核心特性一览

| 模块 | 核心亮点 |
| --- | --- |
| **🖋 极致压感手感** | Direct2D 干湿分层零锯齿渲染 · 零收缩 Taubin 保角平滑 · 钢笔 / 圆珠笔 / 压感粉笔 · 停笔 450ms 自动拟合标准图形 · 左上角靠近自动隐身工具提示 |
| **🎯 笔侧键星盘 & 快捷键** | 侧键四向快划（撤销/重做/回笔/橡皮）+「请抬笔」防误写保护 + 0.28s 10 向环形菜单；`Ctrl+,` **81 项全自定义快捷键**（主/备双键、冲突交换、**JSON 导入导出迁移**、AI 面板课堂键透传） |
| **🤖 原生手写 Agent & 回放** | **限定题区和答区**双框隔离 · 骨架字形落墨与分式/根号排版 · 参数错误最多自动纠错 2 次 · **写完自动回放** · `F11` 回放、`←/→` 逐笔步进、`Shift+←/→` 按解题步骤跳步与每步自动暂停 |
| **🔌 本机无端口 MCP** | 内置 [`inkstudio_mcp.py`](./inkstudio_mcp.py)（仅用 Python 标准库，零开放网络端口），支持外部桌面 Agent 观察画板、预览落点、批量落墨、插空与请求改设置 |
| **📺 双窗零干扰授课** | `F8` 独立学生纯净窗 · `F9` 冻结防剧透（设备重建仍保冻结帧）· `F10` 教师私人层 · `M` 透视/遮挡幕布 · `L` 渐隐激光笔 · `G` 聚光灯 · 课堂倒计时 |
| **📐 讲义批注 & 安全绘图** | `I` 键原地撕开讲义解题空白 · 400 页 PDF 96 MiB 显存预算流式加载 · **原生 C++ 矢量 PDF 导出**（99.85% 笔锋还原，无 Python 可用）· `inkplot` 零 `eval` 本地数学绘图 · 9 套可编辑矢量模板 · 三槽 `.bak` 原子防丢 |

---

## 🚀 快速上手：用一份讲义开始上课

1. **打开白板**：从 [Releases](https://github.com/orangelvcn/InkStudio/releases) 下载 `InkStudio.exe` 放进任意有写入权限的目录，双击即用。首次教程按 `Esc` 跳过，随时按 `F1` 重看。
2. **给这节课建档**：按 `Ctrl+N` 新建独立板书（例如 `高数-二重积分.ink`）。按 `Ctrl+O` 导入 PDF，或直接把讲义拖进画布；临时加题可用 `Ctrl+V` 粘贴截图。
3. **开启双窗共享**：按 `F8` 打开「InkStudio · 学生画面」，在腾讯会议 / OBS 中**只共享学生窗口**，彻底隔离教师工具栏、私人层、手势框与 AI 面板。
4. **丝滑边写边讲**：按 `L` 用自动淡出的激光笔圈条件，按 `B` 或侧键上划回到普通笔；题目之间写不下时，按 `I` 在分隔处向下拖出空白区。
5. **发课后资料**：按 `Ctrl+Shift+P` 导出批注 PDF（同名自动提示另存编号副本，保护原件）；只需发一道题时，按 `S` 套索圈选公开笔迹后 `Ctrl+C` 直接贴进聊天窗口。

> **自动保存与防丢机制**：板书每 0.8s 无感增量落盘并维护三槽 `.bak` 备份。`Ctrl+S` 快速导出整张画布为 PNG，`Ctrl+Shift+S` 另存 `.ink`，`Ctrl+Shift+R` 随时将历史备份恢复到独立副本。

---

## 🤖 一次备课，课上逐笔按步回放

在画板上放好题目，按 **`Ctrl+Q`** 切到「手写答题」，勾选 **限定题区和答区**（课上演示可先 `F9` 冻结学生窗并勾选 **写完回放**），依次框选题目和空白答区，模型即可在限定答区内亲笔书写推导、红笔标结论与分式根号公式：

<p align="center">
  <img src="./docs/handwriting.png" alt="原生手写 Agent 实际画布截图：二次函数最值推导与带根号分式的定积分" width="560" />
</p>

| 课堂讲解操作 | 默认快捷键 / 入口 |
| --- | --- |
| 回放当前视口内最近一轮 AI 笔迹 | `F11` |
| 回放套索选区（未选中时回放当前画面） | `Shift+F11` |
| 暂停 / 继续、加速 / 减速 | `空格`，`↑` 加速，`↓` 减速 |
| 逐笔后退 / 前进（保持暂停） | `←` / `→` |
| 按解题步骤（作答块）前后跳步 | `Shift+←` / `Shift+→` |
| 讲完一步自动停下来提问 | `教学 → 笔迹回放 → 每个作答块后暂停` |
| 退出回放并显示完整结果 | `Esc` |

- **出题上板 & 自然语言配置软件**：在 AI 面板切到「出题上板」可生成先编辑再插入的题卡；切到「配置软件」可用一句话调整笔色、笔宽、底色与快捷键，**经教师弹窗核对确认后才生效**。
- **连接外部本机 Agent（MCP）**：详见 [Agent 与 MCP 接入指南](./docs/Agent.md)。

<p align="center">
  <img src="./docs/agent-settings.png" alt="AI 助手提议修改书写偏好与快捷键的教师端核对弹窗" width="660" />
</p>

---

## ⌨ 81 项自定义快捷键 & 笔侧键星盘

按 **`Ctrl+,`**（或「文件 → 自定义快捷键」）打开淡紫快捷键工作台：全部 9 大类 **81 个动作**均可分别绑定主/备双键，兼容高曼 / Wacom 等数位板映射键，冲突时支持一键交换或直接按新键重录，并支持 **导入 / 导出 JSON** 一键跨机迁移。AI 面板空闲时也可直接响应投屏、冻结、私人层与回放等课堂快捷键。

<p align="center">
  <img src="./docs/shortcuts.png" alt="81 项自定义快捷键工作台，支持主键/备用键与 JSON 导入导出" width="760" />
</p>

### 笔侧键四向快划与 0.28s 10 向环形菜单

按住笔侧键（或鼠标右键）立即划动松开执行，松开前划回起点或按 `Esc` 取消；松开侧键若笔尖仍贴板，「请抬笔」保护机制确保滑出虚线框也**绝不误墨或误擦**。按住停顿约 **0.28 秒**展开 10 向环形菜单（11 点钟方向一键「框题」，1 点钟方向一键「回笔」）。左上角工具提示在笔尖靠近时自动隐身，穿透书写不挡笔。

<table>
  <tr>
    <td align="center" width="38%">
      <img src="./docs/pen-menu.png" alt="0.28s 10 向环形菜单实拍" width="270" /><br />
      <sub><b>0.28s 10 向环形菜单</b>（11 点方向框题 · 1 点方向回笔）</sub>
    </td>
    <td align="center" width="38%">
      <img src="./docs/swipe.png" alt="淡紫虚线四向快划手势区实拍" width="270" /><br />
      <sub><b>淡紫虚线四向快划</b>（←撤销 · →重做 · ↑回笔 · ↓橡皮）</sub>
    </td>
    <td align="center" width="24%">
      <img src="./docs/tool-hint.png" alt="左上角靠近自动隐身工具提示" width="200" /><br />
      <sub><b>靠近自动隐身工具提示</b></sub>
    </td>
  </tr>
</table>

---

## 📐 AI 框选解题 & 本地安全数学绘图 (`inkplot`)

按 `Q`、`F7` 或侧键星盘「框题」，用笔框住任意题目（含学生手写过程），松笔即向已配置的视觉模型（支持 **OpenAI Chat / Responses、DeepSeek、Google Gemini 原生、Anthropic Claude**，5 组 DPAPI 加密槽位）发起流式解题或批改，全程仅教师可见。

输入绘图要求点击「画图」，模型只输出结构化 JSON 参数，由 InkStudio 在**本机零 `eval` 离线计算**函数、参数方程、极坐标与二重积分阴影，支持本地微调重绘后一键插入板书：

<p align="center">
  <img src="./docs/integral.png" alt="inkplot 本地绘制的二重积分区域 D 示意图" width="440" />
</p>

---

## 📺 课堂隐私与投屏隔离矩阵

| 课堂操作 | 学生窗口 (`F8`) | 课后导出的 PNG / PDF |
| --- | --- | --- |
| `F9` 冻结画面 | 停在上一帧，再按一次同步 | 按当前公开内容导出 |
| `F10` 切到私人层 | 彻底不可见 | 不包含私人层 |
| `M` 拖出幕布 | 100% 不透明遮挡，点按揭开 | **会导出幕布下的公开答案** |
| 打开教程、快捷键页、AI 面板或缩略图 | 彻底不可见 | 不包含这些界面 |
| 将 `inkplot` 示意图或 AI 题卡插入公开层 | 同步后可见 | 导出范围内可见 |

<details>
<summary><b>📋 常用默认快捷键速查表（点击展开）</b></summary>

| 分类 | 默认快捷键 |
| --- | --- |
| **换笔与笔宽** | `1` 黑笔 · `2` 紫笔 · `3` 红笔 · `4` / `H` 荧光笔 · `B` 返回普通笔 · `[` / `]` 调宽度 |
| **擦除与撤销** | `E` 整笔橡皮 · `X` 局部橡皮 · `Ctrl+Z` 撤销 · `Ctrl+Y` / `Ctrl+Shift+Z` 重做 |
| **画布与翻页** | `空格` 临时平移 · `Ctrl+滚轮` 缩放 · `Ctrl+0` 适应窗口 · `PageUp` / `PageDown` 翻页 · `F6` 缩略图 |
| **选区与编辑** | `S` 套索 · `Del` 删除 · `Ctrl+←/→` 旋转 · `Ctrl+D` 原生复制 · `Ctrl+C/V` 剪贴板 · `I` 向下插白 |
| **几何作图** | `R` 直尺与量角器 · `J` 直线 · `D` 虚线 · `U` 拖动顶点 · `T` 教学菜单（9 套矢量模板） |
| **课堂与 AI** | `F8` 学生窗 · `F9` 冻结 · `F10` 私人层 · `L` 激光笔 · `M` 幕布 · `G` 聚光灯 · `F` 专注 · `Q`/`F7` 框题 · `Ctrl+Q` AI 面板 · `Ctrl+,` 快捷键 |

</details>

---

## 🗂 项目源码结构

```text
InkStudio/
├── build.bat                    # 一键编译与五套 C++ 回归测试入口
├── inkstudio_mcp.py             # 本机零端口 Windows stdio MCP 服务（纯 Python 标准库）
├── README.md                    # 项目总览
├── 使用说明.md                  # 完整中文使用手册
├── docs/                        # Agent 指南与实拍界面截图
│   ├── Agent.md
│   └── *.png
├── src/                         # 纯血 C++20 / Direct2D / Win32 原生源码
│   ├── main.cpp / ink_app.h     # 应用入口与核心状态定义
│   ├── ink_engine.* / geometry.h# Direct2D 压感笔迹、Taubin 平滑、图形识别与几何引擎
│   ├── renderer.* / *.inl       # 干湿分层渲染、双窗投屏、星盘/快捷键/引导/提示绘制
│   ├── app_input.cpp            # 数位笔 WM_POINTER、侧键四向快划与防误写守卫
│   ├── app_shortcuts.cpp / shortcuts.h  # 81 项自定义快捷键、冲突交换与 JSON 迁移
│   ├── app_writer.cpp / answer_ink.h    # 原生手写 Agent、字形骨架细化、公式排版与步进回放
│   ├── app_agent.cpp / agent.h          # 本机 WM_COPYDATA 协议、偏好合并与教师核对弹窗
│   ├── ai_client.* / ai_panel.* / ai_panel.html / inkplot.js # 多协议 AI 客户端与本地安全绘图
│   ├── pdf_io.* / pdf_writer.* / pdf_job.cpp / export_pdf.py # PDF 流式加载与原生 C++ 矢量导出
│   └── storage.* / board_io.h   # 增量快照、三槽原子防丢与系统剪贴板
└── tests/                       # 自动化回归测试套件（C++ / Python / Node.js）
```

---

## 🛠 从源码构建

环境要求：**Windows x64**、支持 C++20 的 **Visual Studio 2022 / Build Tools**（安装「使用 C++ 的桌面开发」工作负载与 Windows SDK）。

在项目根目录打开 PowerShell（构建前先关闭正在运行的 InkStudio）：

```powershell
.\build.bat
```

编译成功后会在根目录生成最新的 `InkStudio.exe`。

### 自动化回归验证

| 验证命令 | 覆盖范围 |
| --- | --- |
| `.\build.bat test` | 压感书写、擦除、套索、文档存取与损坏恢复 |
| `.\build.bat audit` | 长讲义、百万级笔迹索引与保存重试 |
| `.\build.bat review` | 导出一致性、显卡设备丢失恢复与工具栏布局 |
| `.\build.bat lesson` | 双窗投屏隔离、笔侧键防误写、剪贴板与批注 PDF |
| `.\build.bat ai` | 81 项快捷键、数位板、AI 协议、手写 Agent、MCP 与步进回放 |
| `node tests/plot.js` | `inkplot` 表达式解析、渐近线、参数方程与极坐标 |

> `lesson` 和 `ai` 测试需要本机 Python 与 PyMuPDF，`ai` 测试还需要 WebView2（使用内置模拟服务，无需真实 API Key）；绘图测试需要 Node.js。

---

## 📄 开源协议与第三方声明

本项目采用 **[MIT License](./LICENSE)** 开源发布。

- [Microsoft Edge WebView2 许可](./src/WebView2-LICENSE.txt) · [WebView2 第三方声明](./src/WebView2-NOTICE.txt)
- [KaTeX 许可](./src/KaTeX-LICENSE.txt)
