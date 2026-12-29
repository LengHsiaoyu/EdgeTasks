#pragma once
#include "../domain/et_error.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace et {

struct MarkdownTask {
    std::string title;
    std::optional<std::size_t> parent;  // 同一结果中的从 0 开始的根任务索引
    std::string due;                   // 原始本地日期时间，未提供时为空
    int priority = 1;                  // 2 高、1 中、0 低
    std::size_t line = 0;              // Markdown 中从 1 开始的任务行号
    std::optional<int64_t> dueAt;      // 解析时为空；提交前由调用方解析 due 为 UTC 毫秒
};

std::string_view markdownTemplate();
std::string markdownPrompt();
// UTF-8；根/步骤分别用 0/2 个 ASCII 空格和 `- [ ] ` 开头。
// 可选 `- 日期: YYYY-MM-DD[ HH:MM]`、`- 优先级: 高|中|低` 紧随所属任务，旧“普通”仍兼容。
// 缩进比任务多 2 个 ASCII 空格，字段各最多一次。允许空行与文件开头一个 BOM。
// 返回第一处错误；有源行时，message 以“第 N 行：”开头。
Result<std::vector<MarkdownTask>> parseMarkdownTasks(std::string_view text);

}  // namespace et
