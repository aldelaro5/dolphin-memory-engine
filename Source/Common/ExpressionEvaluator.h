#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace Common
{
std::optional<double> evaluateExpression(std::string_view expression, double x,
                                         std::string* error = nullptr);
}  // namespace Common
