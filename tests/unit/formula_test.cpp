#include "test_framework.hpp"

#include <aster/formula/engine.hpp>

void test_formula() {
    using namespace aster::formula;

    FormulaError err = FormulaError::None;
    const auto sum = evaluate_numeric("12+30", &err);
    ASTER_CHECK(sum.has_value());
    ASTER_CHECK(sum.value() == 42.0);
    ASTER_CHECK(err == FormulaError::None);

    const auto div = evaluate_numeric("12/4", &err);
    ASTER_CHECK(div.has_value() && div.value() == 3.0);

    const auto bad = evaluate_numeric("12/0", &err);
    ASTER_CHECK(!bad.has_value());
    ASTER_CHECK(err == FormulaError::Div0);
    ASTER_CHECK(to_string(err) == "#DIV/0!");

    const auto invalid = evaluate_numeric("abc+1", &err);
    ASTER_CHECK(!invalid.has_value());
    ASTER_CHECK(err == FormulaError::Value);

    // Excel 15 位有效数字：不产生误导性的 17 位浮点尾数
    ASTER_CHECK(format_excel_number(1.0 / 3.0) == "0.333333333333333");
    ASTER_CHECK(format_excel_number(123456789012345.0) == "123456789012345");

    // 1900 日期系统：序列号 1 = 1900-01-01；序列号 60 = 1900-02-29（Lotus 兼容错误）
    const auto d1 = serial_to_date(1);
    ASTER_CHECK(d1.has_value());
    ASTER_CHECK(d1.value().year == 1900 && d1.value().month == 1 && d1.value().day == 1);
    const auto d60 = serial_to_date(60);
    ASTER_CHECK(d60.has_value());
    ASTER_CHECK(d60.value().year == 1900 && d60.value().month == 2 && d60.value().day == 29);
    const auto d61 = serial_to_date(61);
    ASTER_CHECK(d61.has_value());
    ASTER_CHECK(d61.value().year == 1900 && d61.value().month == 3 && d61.value().day == 1);
    ASTER_CHECK(!serial_to_date(0).has_value());
}
