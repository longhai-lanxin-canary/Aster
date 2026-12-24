#include "test_framework.hpp"

#include <aster/model/document.hpp>

void test_model() {
    using namespace aster::model;

    Document doc;
    ASTER_CHECK(doc.node_count() == 1);
    ASTER_CHECK(doc.node(doc.root()) != nullptr);

    const auto para = doc.create_node(NodeKind::Paragraph);
    ASTER_CHECK(para.has_value());
    ASTER_CHECK(doc.append(doc.root(), para.value()).has_value());
    ASTER_CHECK(doc.node(doc.root())->children().size() == 1);
    ASTER_CHECK(doc.node(para.value())->parent() == doc.root());

    auto* p = doc.node(para.value());
    ASTER_CHECK(p->set_property("fo:font-size", std::int64_t{1050}).has_value());
    const auto* size = p->properties().get_as<std::int64_t>("fo:font-size");
    ASTER_CHECK(size != nullptr && *size == 1050);

    const auto raw = doc.create_node(NodeKind::Unknown, NodeState::Preserved);
    ASTER_CHECK(raw.has_value());
    auto* r = doc.node(raw.value());
    ASTER_CHECK(r->state() == NodeState::Preserved);
    ASTER_CHECK(!r->set_property("fo:color", std::string{"#000"}).has_value());
    ASTER_CHECK(r->properties().size() == 0);
    ASTER_CHECK(r->set_preserved(aster::base::ByteBuffer{aster::base::Byte{0x3C},
                                                          aster::base::Byte{0x3E}}).has_value());

    const auto counts = doc.state_counts();
    ASTER_CHECK(counts.modelled == 2);
    ASTER_CHECK(counts.preserved == 1);
    ASTER_CHECK(counts.dropped == 0);
}
