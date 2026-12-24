#include "test_framework.hpp"

#include <aster/font/font_stack.hpp>
#include <aster/layout/engine.hpp>
#include <aster/model/document.hpp>
#include <aster/render/display_list.hpp>

void test_layout() {
    using namespace aster;

    ASTER_CHECK(layout::from_points(10.0) == 1000);
    ASTER_CHECK(layout::to_points(layout::from_points(12.5)) == 12.5);

    const std::string text = "abcdefghijklmnopqrstu";
    const auto lines = layout::measure_and_break(text, layout::Constraints{0, 5000, 0, 1000});
    ASTER_CHECK(lines.has_value());
    ASTER_CHECK(lines.value().size() == 3);   // 5000 / 500 = 10 字符/行，21 字符 → 3 行
    ASTER_CHECK(lines.value().front().first_char == 0);
    ASTER_CHECK(lines.value().front().char_count == 10);
    ASTER_CHECK(!layout::measure_and_break(text, layout::Constraints{0, 0, 0, 1000}).has_value());

    model::Document doc;
    (void)doc.create_node(model::NodeKind::Paragraph);
    layout::StubLayoutEngine engine;
    const auto result = engine.paginate(doc, layout::Constraints{0, 7200, 0, 10000});
    ASTER_CHECK(result.has_value());
    ASTER_CHECK(result.value().pages.size() == 1);

    font::StubFontStack fonts;
    const auto resolved = fonts.resolve({"sans-serif", 10.5, true});
    ASTER_CHECK(resolved.postscript_name == "sans-serif-Bold");

    render::DisplayList dl;
    dl.append(render::DrawText{{}, 1, "Aster"});
    dl.append(render::DrawRect{{}, 0xFF0000FF, true});
    dl.append(render::DrawLine{0, 0, 100, 100, 1});
    ASTER_CHECK(dl.size() == 3);
}
