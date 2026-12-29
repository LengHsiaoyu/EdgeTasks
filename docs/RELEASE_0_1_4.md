# 拾边清单 0.1.4

Windows x64：`out/win/EdgeTasks-0.1.4.exe`，与 `out/win/EdgeTasks.exe` 字节一致。数据库格式仍为 v2。

- 「Markdown 导入与模板 → 浏览」打开 Windows 文件选择器，过滤 `.md`、`.markdown`。选取文件后再点「导入」；取消不导入。仍支持粘贴路径和拖入文件。
- 「查看模板 → 复制模板」复制完整 AI 提示词和示例。把 `xx` 换成任务主题，只保存 AI 输出的清单，不要把提示词本身保存为导入文件。优先级使用高、中、低；旧文件写「普通」仍可导入。
- 只填日期或在日期选择器中留空时间，按本地 00:00 处理；没有日期仍是无期限。已保存的时间不批量改写，明确输入的时间不变。
- 鼠标悬停或选中任务时出现行内编辑和红色删除按钮，主任务另有「添加子任务」。删除仍走原有回收站逻辑；保留右键菜单、完成复选框和键盘操作。展开箭头放大，主任务的展开命中区从 32 DIP 扩到 38 DIP。

## 为什么改

| 文件 | 改动与理由 |
|---|---|
| `src/ui/et_import.cpp`、`CMakeLists.txt` | 「浏览」原本只重读内嵌目录列表，点击后看起来没有反应。改为显式调用 Windows 文件选择器，支持 Unicode 路径，取消和失败不提交导入。 |
| `src/application/et_markdown.*`、`src/ui/et_form.cpp`、`src/application/et_services.cpp` | 界面与新模板均使用「中」，导入兼容「普通」，不改变数据库优先级数值。提示词和可导入示例分开组织。 |
| `src/platform/et_platform.*`、`src/ui/et_calendar.cpp` | 编辑框、日历和 Markdown 路径统一按当天 00:00 解释仅日期的期限。 |
| `src/ui/et_app.*` | 使用同一套 DPI 缩放坐标绘制按钮和判定点击，给任务文本和复选框留空间；删除图标用不受强调色控制的红色。 |
| `tests/test_win_ui.cpp`、`tests/test_markdown.cpp`、`tests/test_row_actions.inc` | 覆盖 00:00、模板内容、「中／普通」、层级与导入事务，以及不同 DPI 下的按钮命中、拖出取消和删除确认。 |

Windows Release / Debug 各 8/8、Linux 5/5。用户文件在临时库导入 22 个主任务和 44 个子任务，核对了日期、优先级与所属父任务。隔离桌面观察到文件选择器打开；未在用户前台手动验收选取。任务行有离屏预览 `out/row-actions/row-actions-preview.png`。原文件与正式任务数据库未改动。
