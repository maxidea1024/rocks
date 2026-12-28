// 쿠킹한 지형 component의 byte 형식 시험이다(Docs/Design/Terrain 9.7.3절): 왕복, 헤더와 수의 손상,
// 모든 자리의 잘림, 남는 byte, 유한하지 않은 값.
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainCookedComponentData.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_cooked_data_format_tests_file {

namespace {

constexpr usize CookedVersionOffset = 4;
constexpr usize CookedReservedOffset = 6;
// 헤더 8, 크기 셋 12, 상자 48 byte 뒤에 delta 수가 온다.
constexpr usize CookedBoxOffset = 20;
constexpr usize CookedDeltaCountOffset = 68;
constexpr usize CookedDeltaOffset = CookedDeltaCountOffset + 4;
constexpr usize CookedDeltas = 3;
constexpr usize CookedBlockCountOffset = CookedDeltaOffset + CookedDeltas * sizeof(float);

bool CookedFill(Array<uint8>& bytes, usize count, uint8 seed) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (!bytes.TryPushBack(static_cast<uint8>(seed + index * 7))) {
            return false;
        }
    }

    return true;
}

// 텍스처 byte는 형식이 들여다보지 않으므로 아무 값이나 넣는다.
bool CookedMake(TerrainCookedComponentData& out) noexcept {
    out.componentSizeQuads = 14;
    out.subsectionSizeQuads = 7;
    out.numSubsections = 2;
    out.localBox = Box<double>(Vec3d(0.0, 0.0, -3.5), Vec3d(14.0, 14.0, 128.25));
    for (usize index = 0; index < CookedDeltas; ++index) {
        if (!out.mipToMipMaxDeltas.TryPushBack(0.5f * static_cast<float>(index)) ||
            !out.heightBlocks.TryPushBack(Vec2(static_cast<float>(index), -1.25f))) {
            return false;
        }
    }

    Array<uint8> first(TerrainAllocator());
    Array<uint8> second(TerrainAllocator());
    return CookedFill(out.heightmap, 40, 3) && CookedFill(first, 24, 90) &&
           out.weightmaps.TryPushBack(Move(first)).IsOk() &&
           out.weightmaps.TryPushBack(Move(second)).IsOk() && CookedFill(out.grassMap, 17, 41);
}

bool CookedSame(Span<const uint8> left, Span<const uint8> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

ErrorCode CookedReadError(Span<const uint8> bytes) noexcept {
    auto read = TerrainCookedComponentData::TryRead(bytes);
    return read ? ErrorCode::None : read.Error();
}

} // namespace

TEST(Terrain_CookedComponentFormatRoundTrip) {
    TerrainCookedComponentData data;
    REQUIRE(CookedMake(data));
    Array<uint8> bytes(TerrainAllocator());
    REQUIRE(data.TryWrite(bytes));
    auto read = TerrainCookedComponentData::TryRead(bytes.View());
    REQUIRE(read);
    const TerrainCookedComponentData& same = read.Value();
    CHECK(same.componentSizeQuads == 14 && same.subsectionSizeQuads == 7 &&
          same.numSubsections == 2);
    CHECK(same.localBox.min == data.localBox.min && same.localBox.max == data.localBox.max);
    REQUIRE(same.mipToMipMaxDeltas.Size() == CookedDeltas &&
            same.heightBlocks.Size() == CookedDeltas && same.weightmaps.Size() == 2);
    CHECK(same.mipToMipMaxDeltas[2] == 1.0f && same.heightBlocks[1] == Vec2(1.0f, -1.25f));
    CHECK(CookedSame(same.heightmap.View(), data.heightmap.View()));
    CHECK(CookedSame(same.weightmaps[0].View(), data.weightmaps[0].View()));
    CHECK(same.weightmaps[1].IsEmpty());
    CHECK(CookedSame(same.grassMap.View(), data.grassMap.View()));

    // 다시 쓰면 같은 byte다.
    Array<uint8> again(TerrainAllocator());
    REQUIRE(same.TryWrite(again));
    CHECK(CookedSame(bytes.View(), again.View()));
}

TEST(Terrain_CookedComponentFormatRejectsDamage) {
    TerrainCookedComponentData data;
    REQUIRE(CookedMake(data));
    Array<uint8> original(TerrainAllocator());
    REQUIRE(data.TryWrite(original));
    REQUIRE(CookedReadError(original.View()) == ErrorCode::None);

    for (usize length = 0; length < original.Size(); ++length) {
        if (CookedReadError(Span<const uint8>(original.Data(), length)) != ErrorCode::CorruptData) {
            CHECK(false);
            break;
        }
    }

    const auto mutated = [&](usize offset, uint8 value) noexcept {
        Array<uint8> copy(TerrainAllocator());
        if (!copy.TryAppend(original.View())) {
            return ErrorCode::OutOfMemory;
        }

        copy[offset] = value;
        return CookedReadError(copy.View());
    };
    CHECK(mutated(0, 'X') == ErrorCode::CorruptData);
    CHECK(mutated(CookedVersionOffset, 0) == ErrorCode::CorruptData);
    CHECK(mutated(CookedVersionOffset, TerrainCookedComponentData::Version + 1) ==
          ErrorCode::Unsupported);
    CHECK(mutated(CookedReservedOffset, 1) == ErrorCode::CorruptData);
    // 수가 남은 byte보다 크면 할당하기 전에 거부한다.
    CHECK(mutated(CookedDeltaCountOffset + 3, 0xff) == ErrorCode::CorruptData);
    CHECK(mutated(CookedBlockCountOffset + 3, 0xff) == ErrorCode::CorruptData);
    // 지수가 모두 1인 값은 무한대나 NaN이다.
    const auto notFinite = [&](usize exponentByte) noexcept {
        Array<uint8> copy(TerrainAllocator());
        if (!copy.TryAppend(original.View())) {
            return ErrorCode::OutOfMemory;
        }

        copy[exponentByte] = 0x7f;
        copy[exponentByte - 1] = 0xf8;
        return CookedReadError(copy.View());
    };
    CHECK(notFinite(CookedDeltaOffset + sizeof(float) - 1) == ErrorCode::CorruptData);
    CHECK(notFinite(CookedBoxOffset + sizeof(double) - 1) == ErrorCode::CorruptData);

    REQUIRE(original.TryPushBack(uint8{0}));
    CHECK(CookedReadError(original.View()) == ErrorCode::CorruptData);
}

} // namespace rocks::test::terrain_cooked_data_format_tests_file
