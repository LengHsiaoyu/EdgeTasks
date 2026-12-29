# 拾边清单 EdgeTasks

拾边清单是一款适合放在屏幕边缘的 Windows 待办工具。展开面板可以整理任务，收起后只留一条小窗，用来看当前清单的下一项待办。程序是一个原生 Win32 EXE，无需安装或注册账号；任务保存在本机，离线也能使用。

## 下载与运行

前往 [GitHub Releases](https://github.com/LengHsiaoyu/EdgeTasks/releases/latest)，下载 `EdgeTasks-<版本号>.exe`，双击运行。发行版适用于 Windows x64。升级前先从托盘选择「完全退出」，再运行新版；默认会沿用原来的任务库。

## 主要功能

- **任务与清单**：创建多个清单，为任务设置期限、优先级和备注，也可把任务拆成一层子任务。支持标题搜索、手动排序、按优先级或期限排序，以及跨清单移动。
- **面板与小条**：点击「—」收起面板，点击小条再展开。小条支持隐私模式，只显示待办数量。主窗口和小条可以拖动边缘调整大小。
- **Markdown 导入**：把 Markdown 待办清单批量追加到当前清单。导入前会校验格式，出错时显示行号，不会导入半份清单。
- **回收站**：删除的任务和清单可还原，也可在确认后永久删除。默认保留 30 天，可自定义或关闭自动清理。
- **外观**：背景可跟随 Windows，也可单独选择浅色或深色。基础强调色可单独设置，支持 HEX 和 RGB。

## 导入一份 Markdown 清单

先切换到目标清单，再打开「⋯ → Markdown 导入与模板」。将下面的示例保存为 UTF-8 编码的 `.md` 文件，在导入窗口选择该文件并点击「导入」。

```markdown
- [ ] 准备项目报告
  - 日期: 2027-01-08 18:00
  - 优先级: 高
  - [ ] 整理实验数据
  - [ ] 检查图表
- [ ] 提交报告
```

主任务顶格，子任务缩进两个空格。日期和优先级可以省略；日期可写成 `YYYY-MM-DD` 或 `YYYY-MM-DD HH:MM`，优先级可用「高」「中」「低」。重复导入同一文件会再次追加，不会合并已有任务。

## 数据与备份

默认数据库是 `%LOCALAPPDATA%\EdgeTasks\tasks.db`。备份前请完全退出程序，再复制数据目录。若需要一个独立的试用库，可在 PowerShell 中用 `--data-dir` 指定另一个目录，例如：

```powershell
$demo = Join-Path $env:TEMP ('EdgeTasks-demo-' + [guid]::NewGuid())
New-Item -ItemType Directory -Path $demo | Out-Null
.\EdgeTasks-0.1.7.exe --data-dir "$demo"
```

## 从源码构建

项目使用 C++20、Win32 和静态链接的 SQLite，通过 CMake 构建。在仓库根目录运行下列命令。

**Linux / WSL：交叉构建 Windows x64**（需要 CMake 3.25+、Ninja、Python 3 和 Zig；已用 Zig 0.17.1 验证）

```bash
export ZIG="$(command -v zig)"
cmake --preset win-release-zig
cmake --build out/win --parallel
```

产物位于 `out/win/EdgeTasks.exe`，同时生成带版本号的副本。Windows 原生 MSVC 构建方式见[构建说明](docs/BUILD.md)。

**Linux：运行原生测试**（需要 CMake、Ninja 和支持 C++20 的编译器；不构建 GUI）

```bash
cmake --preset linux-native
cmake --build out/linux --parallel
ctest --test-dir out/linux --output-on-failure --no-tests=error
```

## 文档与反馈

- [v0.1.7 版本说明](docs/RELEASE_0_1_7.md)
- [回收站、数据库迁移与回退](docs/RELEASE_0_1_3.md#数据库升级与回退)
- [发布与检查更新](docs/UPDATE_CHANNEL.md)
- [第三方依赖及许可](third_party/LOCK.md)

遇到问题或有功能建议，可以到 [GitHub Issues](https://github.com/LengHsiaoyu/EdgeTasks/issues) 反馈。提交前请检查截图或日志中是否含有任务标题等私人信息，不要上传任务数据库。

## 许可

仓库尚未声明项目源码的许可证。第三方组件的许可见[依赖说明](third_party/LOCK.md)。
