#include <aster/formula/engine.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace aster::formula {

std::string_view to_string(FormulaError error) noexcept {
    switch (error) {
        case FormulaError::None:  return "";
        case FormulaError::Div0:  return "#DIV/0!";
        case FormulaError::Value: return "#VALUE!";
        case FormulaError::Ref:   return "#REF!";
        case FormulaError::Name:  return "#NAME?";
        case FormulaError::Num:   return "#NUM!";
        case FormulaError::Null:  return "#NULL!";
    }
    return "#VALUE!";
}

std::string format_excel_number(double value) {
    if (!std::isfinite(value)) {
        return std::string{to_string(FormulaError::Num)};
    }
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*g", kExcelSignificantDigits, value);
    return std::string{buffer};
}

base::Result<ExcelDate> serial_to_date(std::int64_t serial) {
    if (serial < kExcelEpochSerial) {
        return base::Error::make(base::ErrorCode::InvalidArgument,
                                 "excel serial must be >= 1");
    }
    // M0 最小实现：以 1900-01-01 为起点逐日推进（正确处理 1900 闰年错误）
    // M3 替换为 O(1) 整数日历算法并覆盖 1904 日期系统
    int year = 1900;
    int month = 1;
    int day = 1;
    for (std::int64_t remaining = serial - 1; remaining > 0; --remaining) {
        // Excel 1900 日期系统刻意将 1900 视为闰年（兼容 Lotus 1-2-3 的 1900-02-29 缺陷）
        const bool leap = (year == 1900) ||
                          ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0));
        const int days_in_month[] = {31, leap ? 29 : 28, 31, 30, 31, 30,
                                     31, 31, 30, 31, 30, 31};
        ++day;
        if (day > days_in_month[month - 1]) {
            day = 1;
            ++month;
            if (month > 12) {
                month = 1;
                ++year;
            }
        }
    }
    return ExcelDate{year, month, day};
}

base::Result<double> evaluate_numeric(std::string_view expression,
                                      FormulaError* out_error) {
    auto fail = [out_error](FormulaError err, std::string_view msg) {
        if (out_error != nullptr) {
            *out_error = err;
        }
        return base::Result<double>{base::Error::make(base::ErrorCode::InvalidArgument,
                                                      std::string(msg))};
    };
    if (out_error != nullptr) {
        *out_error = FormulaError::None;
    }

    // M0 最小实现：支持 "a + b" / "a - b" / "a * b" / "a / b"
    std::size_t op_pos = std::string_view::npos;
    char op = '\0';
    for (std::size_t i = 1; i < expression.size(); ++i) {
        const char c = expression[i];
        if (c == '+' || c == '-' || c == '*' || c == '/') {
            op_pos = i;
            op = c;
            break;
        }
    }
    if (op_pos == std::string_view::npos) {
        double value = 0.0;
        const auto [ptr, ec] = std::from_chars(
            expression.data(), expression.data() + expression.size(), value);
        if (ec != std::errc{} || ptr != expression.data() + expression.size()) {
            return fail(FormulaError::Value, "invalid numeric literal");
        }
        return value;
    }

    double lhs = 0.0;
    double rhs = 0.0;
    const auto r1 = std::from_chars(expression.data(), expression.data() + op_pos, lhs);
    const auto r2 = std::from_chars(expression.data() + op_pos + 1,
                                    expression.data() + expression.size(), rhs);
    if (r1.ec != std::errc{} || r2.ec != std::errc{} ||
        r1.ptr != expression.data() + op_pos ||
        r2.ptr != expression.data() + expression.size()) {
        return fail(FormulaError::Value, "invalid binary expression");
    }
    switch (op) {
        case '+': return lhs + rhs;
        case '-': return lhs - rhs;
        case '*': return lhs * rhs;
        case '/':
            if (rhs == 0.0) {
                return fail(FormulaError::Div0, "division by zero");
            }
            return lhs / rhs;
        default:
            return fail(FormulaError::Value, "unknown operator");
    }
}

} // namespace aster::formula
