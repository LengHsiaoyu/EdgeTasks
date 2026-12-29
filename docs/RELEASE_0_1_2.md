# 拾边清单 0.1.2

- 子窗口默认在主面板内打开。拖住标题栏，鼠标越过主面板边缘后会转为浮窗，拖回面板内可重新嵌入。切换复用原窗口和输入控件；浮窗仍由主面板拥有，不独立占用任务栏。清单下拉是定位菜单，仍留在面板内。
- 「⋯ → 用户反馈」支持问题和建议。打开邮件草稿预填收件人、主题、说明和程序版本，不自动发送。「复制反馈」适用于没有默认邮件客户端、使用网页邮箱或内容较长的情况。详见 [邮件反馈](FEEDBACK_WITHOUT_SERVER.md)。
- Windows x64 Release：`out/win/EdgeTasks-0.1.2.exe`，与 `out/win/EdgeTasks.exe` 内容一致。

## 改动与验证

| 文件 | 原因 |
|---|---|
| `src/ui/et_skin.*`、`src/ui/et_app.*` | 在原 HWND 上切换子窗口和有主窗口的浮窗，使拖动不再受主面板裁剪。主窗口的模态状态和嵌套确认仍沿用同一组窗口；面板缩放只约束仍嵌入的窗口。 |
| `src/application/et_feedback.*`、`src/ui/et_feedback_dialog.cpp` | 分离草稿生成和窗体交互；不用服务器、SMTP 密码或令牌。默认邮件应用只在用户点按钮时打开。 |
| `src/platform/et_platform.*`、`src/ui/et_import.cpp` | 反馈和 Markdown 模板共用剪贴板辅助函数。 |
| `CMakeLists.txt`、`resources/app.rc` | 打包 0.1.2，生成新的版本化文件名并注册反馈测试。 |
| `tests/test_drag.inc`、`tests/test_win_ui.cpp`、`tests/test_feedback.cpp` | 覆盖拖出、拖回、嵌套恢复、保留输入，测试反馈类型、中文编码和超长草稿降级。 |

清理后重新构建，Windows Release、Debug 各 7/7 项，Linux 4/4 项。窗口自动化在隔离桌面运行；未进行真实多屏拖动、邮件客户端联调或邮件投递测试。

## 冗余文件清单

| 已删除 | 范围 | 文件数 |
|---|---|---:|
| 实验构建树 | `out/delete-dev`、`out/delete-win`、`out/drag-dev`、`out/drag-dev-debug`、`out/linux-calendar-check`、`out/md-dev`、`out/storage-review`、`out/storage-review-sanitize`、`out/win-calendar-check`、`out/win-calendar-debug` | 541 |
| 旧预览、截图和调试日志 | `out/` 中未保留为文档证据的临时产物；旧弹窗 BMP 可用测试程序复现，PNG 证据保留 | 51 |
| 旧版可执行文件 | Release、Debug 下的 `EdgeTasks-0.1.1.exe` | 2 |
| 旧人工验收脚本 | `tools/` 中固定指向当时进程、演示数据或桌面的 PowerShell 脚本；不再参与构建或测试，可从 Git 历史恢复 | 25 |
| SQLite 多余内容 | 未参与构建的 `shell.c`、`sqlite3ext.h`，以及项目根下已解包的 `sqlite.zip` | 3 |

合计删除 622 个文件，文件尺寸合计 1,034,432,342 字节（约 1.03 GB）。保留现用源码、构建脚本、测试与夹具、交接资料及原始交接 ZIP、项目日志、文档引用的预览证据、当前三套构建和工具链；未读取或改动正式任务数据库。
