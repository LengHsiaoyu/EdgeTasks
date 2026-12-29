# M2 稳定性修复

本轮针对现有功能修复缺陷，不改变 SQLite 的 `application_id` 或 `user_version=1`，也不启用 M3 导入导出。原 Git 版本 `2c78047` 保留了变更前实现；本轮自动测试使用隔离的临时数据库，从未打开正式数据目录。

## 改了什么，为什么改

| 文件 | 问题与修改 |
|---|---|
| `src/ui/et_app.cpp`、`src/ui/et_app.hpp` | 标题栏命中条件误排除编号更小的 `—`、`×`，点击被当作拖动。列表全量刷新会丢失选中项，改按任务 ID 恢复。F2 可编辑选中任务，搜索框 Ctrl+Z 不再撤销任务操作。表单在原来的固定等待超时后可能继续落库，导致重试重复写；现在等待明确结果，消息未送达时轮询队列，并避免旧快照覆盖较新的状态。 |
| `src/ui/et_form.cpp` | 表单提示支持 `18:00`，但旧解析分支不可达；现支持纯时间、空白无期限，并拒绝非法长度、日期和编码。展示日期的相对短格式不能反向解析，改用绝对日期编辑，未修改期限时保留原始毫秒与提醒设置。清单保存失败不再关闭对话框，改行内提示并保留输入。 |
| `src/ui/et_m2.cpp` | 搜索曾只折叠查询词，现同时处理查询和标题的 ASCII 大小写及 NFC。弹出菜单按稳定 ID 操作，避免数据库回包重排后使用旧指针或行号。管理清单和回收站直接传 UTF-16，避免将 UTF-8 交给系统本地代码页。 |
| `src/application/et_services.cpp` | 已恢复的任务不能被旧的回收站操作永久删除；恢复已完成步骤会重算父项，重复发送“重开”不会清掉待办父项已完成的步骤。归档/删除当前清单与活动 ID 写入在同一事务内，偏好写入失败时一并回滚。已达到最大排序序号的集合在事务内按原顺序压紧，包含隐藏或已删除记录，避免整数溢出。 |
| `src/storage/et_store.cpp`、`src/storage/et_store.hpp` | 查询错误不能当作正常的行扫描结束；失败时回滚。事务内校验不再提前更新已提交缓存，提交失败时保留真实 SQLite 错误码。 |
| `CMakeLists.txt`、`tests/test_win_ui.cpp`、`tests/test_storage.cpp` | 共享 Windows 窗口实现与控制台回归测试；测试直接覆盖标题栏命中、日期、搜索、选中项、工作线程完成队列及事务故障、回收站、排序边界。 |

## 复测

从工程根目录执行（工具链环境见 [BUILD.md](BUILD.md)）：

```bash
for build in out/linux out/win out/win-debug; do
    cmake --build "$build" --parallel 4 &&
    ctest --test-dir "$build" --output-on-failure --no-tests=error || exit 1
done
```

- Linux Debug：2/2 CTest 目标通过；存储套件 254 个断言通过（含后续撤销修复）。
- Windows x64 Release 和 Debug：各 3/3 CTest 目标通过；`win_ui` 在 Windows 上以隐藏控件运行，Release 73 个断言通过（含后续工作线程回归）。
- 可运行产物：`out/win/EdgeTasks.exe`（Release）、`out/win-debug/EdgeTasks.exe`（Debug），均为 PE32+ GUI x64。可用 `sha256sum` 复核当前实际产物。

## 后续修复：勾选撤销与批量确认

| 文件 | 问题与修改 |
|---|---|
| `src/application/et_services.hpp`、`src/application/et_services.cpp`、`src/domain/et_model.hpp` | 之前仅凭任务行仍存在就允许撤销，会覆盖用户后续操作。现在记录组内变更前后状态，撤销时在事务内核对整组内容和成员，不只比较毫秒时间。仅还原确实被改动的完成时间，不改原已完成或独立删除的步骤。 |
| `src/application/et_worker.hpp`、`src/application/et_worker.cpp` | 撤销状态放在数据库工作线程，按每次提交检查；修改后的任务即使改回原值也不会找回旧记录。无关编辑不取消撤销，回收站恢复会取消。五秒从实际勾选提交起算，按键时判断时限，重复的同态请求不会延长。 |
| `src/ui/et_app.hpp`、`src/ui/et_app.cpp`、`src/ui/et_m2.cpp` | 勾选和回收站恢复统一使用工作线程入口。批量确认绑定请求版本；期间有其他提交时拒绝旧确认，避免按旧步骤数执行。 |
| `tests/test_storage.cpp`、`tests/test_win_ui.cpp` | 覆盖同毫秒编辑、原始完成时间保留、无关编辑、超时与计数回绕、编辑后改回、回收站恢复和过期批量确认。工作线程测试使用独立本地临时数据库和可控时钟。 |

## 未覆盖

尚未运行可见桌面的完整人工验收。真人输入法候选确认、150%/200% 缩放、多屏和 Explorer 重启恢复仍待验收。
