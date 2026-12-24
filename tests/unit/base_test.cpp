#include "test_framework.hpp"

#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>

void test_base() {
    using namespace aster::base;

    Result<int> ok{42};
    ASTER_CHECK(ok.has_value());
    ASTER_CHECK(ok.value() == 42);
    ASTER_CHECK(ok.value_or(0) == 42);

    Result<int> err = Error::make(ErrorCode::NotFound, "missing");
    ASTER_CHECK(!err.has_value());
    ASTER_CHECK(err.error().code == ErrorCode::NotFound);
    ASTER_CHECK(err.value_or(7) == 7);
    ASTER_CHECK(to_string(ErrorCode::NotFound) == "not_found");

    MemoryStorage storage;
    const std::string payload = "Aster \x00\x01\xFF bytes";
    ASTER_CHECK(!storage.read("mem://a").has_value());
    ASTER_CHECK(storage.write("mem://a", as_bytes(payload)).has_value());
    const auto read_back = storage.read("mem://a");
    ASTER_CHECK(read_back.has_value());
    ASTER_CHECK(bytes_equal(as_bytes(payload), ByteView{read_back.value().data(),
                                                        read_back.value().size()}));
    ASTER_CHECK(!bytes_equal(as_bytes("abc"), as_bytes("abd")));
}
