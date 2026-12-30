#pragma once

#include <cstdint>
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
class Result {
public:
    constexpr Result(const T& val) noexcept : status_(Status::Ok), has_value_(true), value_(val) {}
    constexpr Result(T&& val) noexcept
        : status_(Status::Ok), has_value_(true), value_(std::move(val)) {}
    constexpr Result(Status err) noexcept : status_(err), has_value_(false), value_{} {}

    constexpr bool ok() const noexcept { return has_value_ && status_ == Status::Ok; }
    constexpr explicit operator bool() const noexcept { return ok(); }
    constexpr Status status() const noexcept { return status_; }
    constexpr const T& value() const noexcept { return value_; }
    constexpr T& value() noexcept { return value_; }

private:
    Status status_;
    bool has_value_;
    T value_;
};

}  // namespace BoobOS
