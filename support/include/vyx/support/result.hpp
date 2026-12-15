#pragma once

#include <optional>
#include <string>
#include <utility>

namespace vyx {

template <typename TValue>
class Result {
public:
    static Result success(TValue value) {
        Result result;
        result.value_ = std::move(value);
        return result;
    }

    static Result failure(std::string message) {
        Result result;
        result.error_ = std::move(message);
        return result;
    }

    bool hasValue() const { return value_.has_value(); }
    TValue& value() { return *value_; }
    const TValue& value() const { return *value_; }
    TValue takeValue() { return std::move(*value_); }
    const std::string& error() const { return error_; }

private:
    std::optional<TValue> value_;
    std::string error_;
};

}
