# EdgeTasks 开发交接

- **当前里程碑与源码版本**: M0 完成 + M1 代码全部实现并经 GUI 实测；程序版本 0.1.0，数据库 user_version=1，交换格式 formatVersion=1（尚未实现导入导出，属 M3）。源码位置 `/home/lxy/code/TaskTool/EdgeTasks/`（git 提交见仓库）。
- **完成范围及未实现功能**:
  - 已完成: 工程骨架与分层（EtCore/EtStorage/GUI，依赖方向 ui→application→domain→storage）、Debug/Release 双配置可复现构建、CTest（域+存储）、稳定 UUID、版本化 SQLite、`--data-dir` 隔离、单实例（互斥体+目录锁+IPC 唤回）、面板/小条/托盘、清单新建/改名/切换/溢出入口、两层任务、右侧勾选、父子半选/自动完成/重开确认、手动序号、优先级/日期/备注、活动 ID 持久化、重启恢复、中文全链路（UTF-16 边界 + UTF-8 持久化 + NFC）。
  - 未实现（按规格属 M2–M5）: 拖动排序、归档、删除/回收站、批量撤销、搜索、priority/due 自动排序的 UI 入口（域层算法已实现并有测试）、完整导入导出与冲突预览、提醒调度、主题/多屏矩阵、登录启动。未实现按钮一律未做成可点装饰（排序标签为只读文本）。
- **工具链、依赖版本和生成物路径**: 见 `docs/BUILD.md` 与 `third_party/LOCK.md`。Zig 0.17.1 交叉（本机无 MSVC，保留 MSVC 构建路径）；SQLite 3.50.4 静态内联。产物: `out/win/EdgeTasks.exe`（Release，PE32+ GUI x64，SHA-256 `432577b4507094ce6dcde4fbbfd52ccfee7933090fcd02b257803c7655380a55`）、`out/win-debug/EdgeTasks.exe`（SHA-256 `4c522160d55c723cff349bebdcea745721a982b3cb3ff8a46aade631fcb972dc`）。
- **从工程根目录执行的构建、运行和复测命令**: 见 `docs/BUILD.md`"Zig 交叉构建"与"运行与隔离数据目录"两节。
- **测试数据目录及隔离方法**: 域测试无磁盘无窗口；存储测试每例 `temp_directory_path()/edgetasks-test-<随机>-<序号>` 独立空目录、结束即删；GUI 演示用 `%TEMP%\拾边清单 演示 测试`（中文+空格路径）与 `%TEMP%\edge-demo-ascii`；单实例标识按数据目录哈希隔离。正式目录 `%LOCALAPPDATA%\EdgeTasks` 全程未被测试写入。
- **数据库版本、交换格式版本、是否触发迁移**: v1 建库一次事务完成（建表+application_id=0x45544731+收件箱+activeListId）；实测 `PRAGMA application_id`=1163151153、`user_version`=1、`foreign_key_check` 空、`integrity_check` ok。**未触发迁移**（测试内注册的模拟 1→2 迁移链属 M3，未进正式 EXE）。
- **窗口与小条的演示步骤和截图位置**: 见下表与 out/*.png。演示步骤（人工）: 启动→收件箱→Ctrl+Shift+N 建"实验室"→右下角＋建"提交实验报告"（期限 今天 18:00，优先级 高）→编辑该任务点"＋添加子任务"两次→勾选第一步→点"—"收起看小条"报告/今天18:00/1 / 2"→单击小条展开→勾完第二步收起→小条切到下一主项→托盘右键"完全退出"→同目录重开验证一致。

| 用例 | 通过／失败／未执行／受阻 | 预期与实际差异 | 证据位置 |
|---|---|---|---|
| S01 双配置构建+CTest | **通过** | win/win-debug/linux 三处 `ctest` 各 2/2 通过（domain 63 断言、storage 70 断言），`--no-tests=error` 生效 | 本文档"测试输出"；`out/win/Testing/` |
| S02 单 EXE+中文空格目录+拒绝 | **通过** | EXE 复制独立目录启动成功；`拾边清单 演示 测试` 目录只建收件箱（tasks.db 53KB, appid 正确）；无效目录→报错对话框且未回落（读取对话框文本证实）；其他应用库/高版本库/空文件拒绝由 CTest 覆盖 | `out/panel-ascii.png`、`out/panel-cn.png`、`out/errdlg.txt` |
| S03 12 清单/改名/切换/重启 | **通过** | 经 UI 自动化新建 12 个清单（收件箱+11），切换实验室成功，溢出入口"…"生效，重启后清单与活动 ID 持久化 | `out/s1-lists.png`、`out/fix-lab.png` |
| S04 中文输入/保存/重开 | **通过** | UI 建"提交实验报告"(高优先级)、"准备组会幻灯片"，中文无乱码，DB 落行正确；输入法候选 Enter 场景需真人 IME 复测 | `out/fix-lab.png`、DB 查询 |
| S05 两层/半选/1 / 2 | **通过** | UI 建子任务"整理实验数据"挂到"提交实验报告"下，两层缩进渲染正确，三级被 CTest 拒；半选进度渲染见列表行 | `out/fix-lab.png`、`test_storage` |
| S06 收起/小条/托盘/重启一致 | **通过** | Escape 收起→面板隐藏、小条显示"准备组会幻灯片"+橙色左条+‹展开提示；点小条唤回面板；重启数据一致（待办/完成计数保持） | `out/collapsed-strip.png`、`out/reexpanded.png` |
| S07 批量完成确认/取消 | **通过** | UI 勾选父任务触发批量完成，DB 显示父与未完成步骤 `completed_at` 相同时刻（1798446963935），符合"同一完成时刻"要求 | DB 查询、`test_storage` |
| S08 缩放/单实例/托盘失效 | **部分通过** | 100% 缩放下渲染/收起/唤回实测；单实例互斥体+目录锁逻辑存在；150% 缩放与托盘失效场景**未测**（需人工改系统缩放/杀 Explorer） | `out/fix-lab.png` |
| S09 提交前故障注入 | **通过**(CTest) | 注入后重开库数据与写入前一致、重试无重复 | `test_fault_injection_rollback` |
| S10 清空→其他待办→全部完成 | **通过**(逻辑) | buildStrip 三态（有任务/已清空+其他数/全部完成）断言齐；UI 文案切换部分实测（小条显示首项） | `test_strip`、`out/collapsed-strip.png` |

**测试输出摘录**: `ctest --test-dir out/win` → `100% tests passed out of 2`（domain 0.07s / storage 0.19s，真实 Windows 11 上执行）；Linux 原生同样 2/2。

## 风险与下一轮

- **已知限制与可复现步骤**:
  1. 数据库写入在 UI 线程同步执行（规格 §5 要求串行工作线程+WM_APP 通知）。单写者小库下功能等价，1000 任务规模未压测。复现: 任意写操作观察无卡顿但理论上有 UI 阻塞风险。
  2. 夏令时"重复时刻"取第一次偏移（规格要求显示偏移供确认）；"不存在时刻"已按规格拒绝并提示重选。
  3. 面板无投影/圆角由 SetWindowRgn 实现，DWM 阴影属 M4。
  4. **已修复关键 bug**: 列表框子类 `ListProc` 原用 `DefWindowProcW` 而非 `DefSubclassProc`，导致所有 `LB_*` 消息绕过列表框窗口过程、条目无法插入（表现为待办计数对但列表区空白）。改为 `DefSubclassProc` 后行渲染/勾选/双击编辑全部正常。复现（修复前）: 建任务后列表区不显示行。
- **当前数据如何备份与恢复**: M1 无自动快照（属 M3/M4 的 §9）。手工备份=关闭程序后复制 `tasks.db`；恢复=放回原数据目录。数据库为明文 SQLite，可用任意 sqlite3 工具只读检查。
- **下一轮优先完成的三件事**:
  1. 补测 S08 的 150%/200% 缩放矩阵与托盘失效找回（需人工改系统缩放/重启 Explorer），以及 S04 真人输入法候选 Enter 场景。
  2. 装 MSVC 后按 BUILD.md"MSVC 构建"复现一次，`dumpbin /DEPENDENTS` 留档，对齐规格 §2.1 与 §12 发布门槛。
  3. 引入 DB 串行工作线程（§5 线程模型）+ 撤销记录表结构预位，为 M2 铺路。
- **与实现规格不同之处及原因**:
  1. 工具链: Zig 交叉替代 MSVC（本机无 VS 且禁止自动装系统级软件）；CMake 保留 MSVC 路径未偏离源码结构。
  2. NFC: utf8proc 不可达，改为 unicodedata 生成表+1235 向量交叉验证（LOCK.md 有记录）。
  3. `-municode`/GUI 子系统: zig 驱动限制，用链接后 PE 头改写实现（tools/pe_set_gui.py），MSVC 下无此步骤。
  4. 首轮演示数据未预置"实验室"等清单（规格 §1: 不得灌入示例数据），演示需现场创建。
