#pragma once
#include <optional>
#include <string>
#include <variant>

namespace et {

// 稳定错误标识。UI 层按 code 映射可读中文，域层消息本身即中文。
enum class ErrKind {
    Validation,          // 输入不合法
    NotFound,            // 目标记录不存在
    Busy,                // 数据库忙
    DiskFull,            // 磁盘满
    ReadOnly,            // 只读
    UnsupportedVersion,  // 库/格式版本不支持
    Corrupt,             // 数据损坏
    StalePreview,        // 预览已过期
    BackupFailed,        // 快照失败
    Io,                  // 一般 IO
};

struct Error {
    ErrKind kind;
    std::string code;    // 稳定标识, 如 "name.duplicate"
    std::string message; // 可读中文
    std::string field;   // 可空: 出错字段
};

template <class T>
struct Result {
    std::variant<T, Error> v;
    Result(T x) : v(std::move(x)) {}
    Result(Error e) : v(std::move(e)) {}
    bool ok() const { return std::holds_alternative<T>(v); }
    T& value() { return std::get<T>(v); }
    const T& value() const { return std::get<T>(v); }
    T& operator*() { return std::get<T>(v); }
    const T& operator*() const { return std::get<T>(v); }
    T* operator->() { return &std::get<T>(v); }
    const T* operator->() const { return &std::get<T>(v); }
    const Error& error() const { return std::get<Error>(v); }
    Error& error() { return std::get<Error>(v); }
};

template <>
struct Result<void> {
    std::optional<Error> err;
    Result() {}
    Result(Error e) : err(std::move(e)) {}
    bool ok() const { return !err; }
    const Error& error() const { return *err; }
};

inline Result<void> okResult() { return Result<void>(); }

}  // namespace et
