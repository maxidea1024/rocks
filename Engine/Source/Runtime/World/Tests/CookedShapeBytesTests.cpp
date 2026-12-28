#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Physics/CookedShapeBytes.h>
#include <string.h>

// 쿠킹 형상의 byte 배치 시험이다(Docs/Design/EngineRuntime 46.10절 시험 8, Docs/Design/Terrain
// 9.7.4절).
namespace cooked_shape_bytes_tests_file {

using namespace rocks;

namespace {

constexpr uint8 ShapeBytes[] = {3, 1, 4, 1, 5, 9, 2, 6};
constexpr uint16 ShapeSlots[] = {7, 0, 65535};

bool MakeShape(CookedShape& shape) noexcept {
    shape.format.libraryVersion = 0x1122334455667788ull;
    shape.format.libraryCommit = 0x99aabbccddeeff00ull;
    shape.format.libraryPatch = 2;
    shape.format.schema = 3;
    shape.format.axisMapping = 4;
    shape.format.unitConversion = 5;
    shape.format.collisionMarginFraction = 0.25f;
    shape.format.collisionMarginMax = 1.5f;
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        shape.hash.bytes[index] = static_cast<uint8>(index + 1);
    }

    return shape.bytes.TryAppend(Span<const uint8>(ShapeBytes, sizeof(ShapeBytes))).IsOk() &&
           shape.materialSlots.TryAppend(Span<const uint16>(ShapeSlots, 3)).IsOk();
}

} // namespace

// 쓴 값을 모두 그대로 읽고, 뒤에 이어 쓴 byte는 남긴다.
TEST(CookedShapeBytes_RoundTrip) {
    SystemAllocator allocator;
    CookedShape shape(allocator);
    REQUIRE(MakeShape(shape));
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    REQUIRE(WriteCookedShape(writer, shape));
    writer.WriteU8(0x5a);
    REQUIRE(writer.Status());

    ByteReader reader(bytes.View());
    auto read = ReadCookedShape(reader, allocator);
    REQUIRE(read);
    const CookedShape& copy = *read.Value();
    CHECK(copy.format.libraryVersion == shape.format.libraryVersion);
    CHECK(copy.format.libraryCommit == shape.format.libraryCommit);
    CHECK(copy.format.libraryPatch == 2 && copy.format.schema == 3);
    CHECK(copy.format.axisMapping == 4 && copy.format.unitConversion == 5);
    CHECK(copy.format.collisionMarginFraction == 0.25f);
    CHECK(copy.format.collisionMarginMax == 1.5f);
    CHECK(copy.hash == shape.hash);
    REQUIRE(copy.bytes.Size() == sizeof(ShapeBytes));
    CHECK(memcmp(copy.bytes.Data(), ShapeBytes, sizeof(ShapeBytes)) == 0);
    REQUIRE(copy.materialSlots.Size() == 3u);
    CHECK(copy.materialSlots[0] == 7 && copy.materialSlots[2] == 65535);
    CHECK(reader.ReadU8() == 0x5a && reader.AtEnd());
}

// 어디서 잘려도, 슬롯 수가 상한을 넘어도 손상이다. 빈 형상과 너무 긴 슬롯 테이블은 쓰지 않는다.
TEST(CookedShapeBytes_RefusesDamage) {
    SystemAllocator allocator;
    CookedShape shape(allocator);
    REQUIRE(MakeShape(shape));
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    REQUIRE(WriteCookedShape(writer, shape));
    for (usize size = 0; size < bytes.Size(); ++size) {
        ByteReader reader(bytes.View().Slice(0, size));
        auto read = ReadCookedShape(reader, allocator);
        CHECK(!read && read.Error() == ErrorCode::CorruptData);
    }

    // 고정부: 형식 40 byte와 해시 뒤가 슬롯 수다.
    constexpr usize SlotCountOffset = 8 + 8 + 4 * 6 + ContentHash::Bytes;
    const uint8 saved = bytes[SlotCountOffset + 3];
    bytes[SlotCountOffset + 3] = 0x7f;
    ByteReader huge(bytes.View());
    auto refused = ReadCookedShape(huge, allocator);
    CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
    bytes[SlotCountOffset + 3] = saved;
    ByteReader restored(bytes.View());
    CHECK(ReadCookedShape(restored, allocator));

    Array<uint8> unused(allocator);
    ByteWriter target(unused);
    CookedShape empty(allocator);
    CHECK(WriteCookedShape(target, empty).Error() == ErrorCode::InvalidArgument);
    REQUIRE(shape.materialSlots.TryResize(CookedShapeMaxMaterialSlots + 1));
    CHECK(WriteCookedShape(target, shape).Error() == ErrorCode::InvalidArgument);
}

TEST(CookedShapeBytes_ReadSurvivesAllocationFailure) {
    SystemAllocator allocator;
    CookedShape shape(allocator);
    REQUIRE(MakeShape(shape));
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    REQUIRE(WriteCookedShape(writer, shape));
    test::NFailAllocator failing(allocator);
    constexpr uint64 MaxAttempts = 16;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        failing.FailOnAttempt(attempt);
        ByteReader reader(bytes.View());
        auto read = ReadCookedShape(reader, failing);
        finished = read.IsOk();
        CHECK(finished || read.Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }

    CHECK(finished);
}

} // namespace cooked_shape_bytes_tests_file
