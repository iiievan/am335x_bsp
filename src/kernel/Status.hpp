#pragma once

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <utility>

namespace BoobOS {

enum class Status : int32_t {
    Ok = 0,
    NoMem = -1,
    InvalidArg = -2,
    Busy = -3,
    TimedOut = -4,
    Deadlock = -5,
    MsgSize = -6,
    Stale = -7,
    NotFound = -8,
    Closed = -9,
    Again = -10,
};

constexpr bool is_ok(Status s) noexcept {
    return s == Status::Ok;
}

template <typename T>
class [[nodiscard]] Result {
public:
    constexpr Result(const T& val) noexcept : status_(Status::Ok), value_(val) {}
    constexpr Result(T&& val) noexcept : status_(Status::Ok), value_(std::move(val)) {}
    constexpr Result(Status err) noexcept
        : status_(err == Status::Ok ? Status::InvalidArg : err) {}

    constexpr bool ok() const noexcept { return value_.has_value(); }
    constexpr explicit operator bool() const noexcept { return ok(); }
    constexpr Status status() const noexcept { return status_; }
    constexpr const T* try_value() const noexcept { return value_ ? std::addressof(*value_) : nullptr; }
    constexpr const T& value() const noexcept {
        if (!ok()) std::abort();
        return *value_;
    }
    constexpr T& value() noexcept {
        if (!ok()) std::abort();
        return *value_;
    }

private:
    Status status_;
    std::optional<T> value_;
};

}  // namespace BoobOS
