#pragma once

#include <optional>
#include <string>
#include <utility>

namespace reskate::core {

/// Represents the outcome of an operation with an optional diagnostic message.
struct Status {
    bool ok = true;
    std::string message;

    static Status Ok() { return {true, {}}; }
    static Status Error(std::string msg) { return {false, std::move(msg)}; }

    explicit operator bool() const noexcept { return ok; }
};

/// Lightweight value-or-error container for C++20 builds.
template <typename T>
class Result {
public:
    Result(T value) : value_(std::move(value)), status_(Status::Ok()) {}
    Result(Status err) : status_(std::move(err)) {}

    [[nodiscard]] bool ok() const noexcept { return status_.ok; }
    [[nodiscard]] explicit operator bool() const noexcept { return status_.ok; }
    [[nodiscard]] const Status& status() const noexcept { return status_; }

    [[nodiscard]] T& value() & { return *value_; }
    [[nodiscard]] const T& value() const& { return *value_; }
    [[nodiscard]] T&& value() && { return std::move(*value_); }

private:
    std::optional<T> value_;
    Status status_;
};

}  // namespace reskate::core
