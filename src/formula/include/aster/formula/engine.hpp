#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>

#include <cstdint>
#include <string>
#include <string_view>

namespace aster::formula {

/// 公式引擎对齐 Excel 行为语义，而非纯数学语义
enum class FormulaError : unsigned char {
    None,
    Div0,   ///< #DIV/0!
    Value,  ///< #VALUE!
    Ref,    ///< #REF!
    Name,   ///< #NAME?
    Num,    ///< #NUM!
    Null,   ///< #NULL!
};

ASTER_API std::string_view to_string(FormulaError error) noexcept;

/// 空白三态：Excel 中 空单元格 / 空字符串 / 数值 0 并不等价
enum class BlankState : unsigned char {
    EmptyCell,
    EmptyString,
    Zero,
};

/// 1900 日期系统：序列号 1 = 1900-01-01，且刻意保留 1900-02-29 的Lotus 兼容错误
ASTER_API constexpr std::int64_t kExcelEpochSerial = 1;
ASTER_API constexpr int kExcelSignificantDigits = 15;

/// 将数值按 Excel 15 位有效数字规则格式化（超过精度部分截断而非四舍五入到 17 位）
ASTER_API std::string format_excel_number(double value);

/// 1900 日期系统：serial → (year, month, day)
struct ExcelDate {
    int year{0};
    int month{0};
    int day{0};
};
ASTER_API base::Result<ExcelDate> serial_to_date(std::int64_t serial);

/// 最小表达式求值器：仅实现数值字面量与二元 + - * /，用于接口与错误传播验证
ASTER_API base::Result<double> evaluate_numeric(std::string_view expression,
                                                FormulaError* out_error = nullptr);

} // namespace aster::formula
