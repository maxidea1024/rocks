// texel 상태 파일(.texels, texels.rign) 시험(Docs/Design/Ignis 14.19.6·14.19.8절): 쓰고 읽은 값이
// 같은지, 다른 할당의 파일과 손상·잘림을 거르는지, 규칙에 맞지 않는 값을 쓰지 않는지 본다.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkFile.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::lightmap_texel_mark_file_tests_file {

namespace {

constexpr uint32 Width = 8;
constexpr uint32 Height = 4;
// 형식 판은 매직 다음 4 byte다.
constexpr usize VersionBegin = 4;
constexpr usize VersionEnd = 8;

bool FillMarks(Array<uint8>& out, usize count, uint32 seed) noexcept {
    if (!out.TryResize(count)) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = static_cast<uint8>((seed + index * 5) % LightmapTexelMarkCount);
    }

    return true;
}

bool IsSame(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0;
}

LightmapTexelMarkKey TestKey() noexcept {
    LightmapTexelMarkKey key;
    key.allocation.bytes[3] = 9;
    key.width = Width;
    key.height = Height;
    return key;
}

LightmapTexelMarkObject ObjectOf(uint64 key, uint32 lod, uint32 empty, uint32 valid,
                                 uint32 invalid) noexcept {
    LightmapTexelMarkObject object;
    object.key.low = key;
    object.lod = lod;
    object.emptyTexels = empty;
    object.validTexels = valid;
    object.invalidTexels = invalid;
    return object;
}

bool FillSet(LightmapTexelMarkSet& set) noexcept {
    set.publishId = Guid{3, 4};
    for (uint32 index = 0; index < 2; ++index) {
        LightmapTexelMarkAtlas atlas(set.atlases.GetAllocator());
        atlas.texture = AssetId{Guid{7, index + 1}};
        atlas.width = Width << index;
        atlas.height = Height;
        if (!FillMarks(atlas.marks, usize{atlas.width} * atlas.height, index) ||
            !set.atlases.TryPushBack(static_cast<LightmapTexelMarkAtlas&&>(atlas))) {
            return false;
        }
    }

    return set.objects.TryPushBack(ObjectOf(1, 0, 1, 2, 3)) &&
           set.objects.TryPushBack(ObjectOf(1, 1, 4, 5, 6)) &&
           set.objects.TryPushBack(ObjectOf(2, 0, 7, 8, 9));
}

} // namespace

TEST(LightmapTexelMarkFile_RoundTripIsExact) {
    SystemAllocator allocator;
    Array<uint8> marks(allocator);
    Array<uint8> bytes(allocator);
    Array<uint8> read(allocator);
    REQUIRE(FillMarks(marks, usize{Width} * Height, 0));
    REQUIRE(WriteLightmapTexelMarkFile(TestKey(), marks.View(), bytes));
    CHECK(bytes.Size() <= MaxLightmapTexelMarkFileBytes(Width, Height));
    REQUIRE(ReadLightmapTexelMarkFile(bytes.View(), TestKey(), read));
    CHECK(IsSame(marks.View(), read.View()));
}

// 다른 할당 파일의 상태를 이 할당의 것으로 읽지 않는다. 실패하면 받는 배열은 그대로다.
TEST(LightmapTexelMarkFile_RejectsOtherAllocations) {
    SystemAllocator allocator;
    Array<uint8> marks(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(FillMarks(marks, usize{Width} * Height, 0));
    REQUIRE(WriteLightmapTexelMarkFile(TestKey(), marks.View(), bytes));
    for (uint32 field = 0; field < 3; ++field) {
        LightmapTexelMarkKey key = TestKey();
        if (field == 0) {
            key.allocation.bytes[0] ^= 1;
        } else {
            // texel 수는 같고 모양만 다르다.
            key.width = field == 1 ? Height : Width / 2;
            key.height = field == 1 ? Width : Height * 2;
        }

        Array<uint8> read(allocator);
        REQUIRE(read.TryPushBack(uint8{77}));
        CHECK(ReadLightmapTexelMarkFile(bytes.View(), key, read).Error() == ErrorCode::CorruptData);
        CHECK((read.Size() == 1 && read[0] == 77));
    }
}

TEST(LightmapTexelMarkFile_EveryDamagedByteIsFound) {
    SystemAllocator allocator;
    Array<uint8> marks(allocator);
    Array<uint8> bytes(allocator);
    Array<uint8> read(allocator);
    REQUIRE(FillMarks(marks, usize{Width} * Height, 0));
    REQUIRE(WriteLightmapTexelMarkFile(TestKey(), marks.View(), bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x01;
        const bool isVersion = index >= VersionBegin && index < VersionEnd;
        CHECK(ReadLightmapTexelMarkFile(bytes.View(), TestKey(), read).Error() ==
              (isVersion ? ErrorCode::Unsupported : ErrorCode::CorruptData));
        bytes[index] ^= 0x01;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadLightmapTexelMarkFile(bytes.View().Left(size), TestKey(), read).Error() ==
              ErrorCode::CorruptData);
    }
}

TEST(LightmapTexelMarkFile_WriteRejectsWrongData) {
    SystemAllocator allocator;
    Array<uint8> marks(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(FillMarks(marks, usize{Width} * Height, 0));
    CHECK(
        WriteLightmapTexelMarkFile(TestKey(), marks.View().Left(marks.Size() - 1), bytes).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(WriteLightmapTexelMarkFile({}, {}, bytes).Error() == ErrorCode::InvalidArgument);
    marks[2] = LightmapTexelMarkCount;
    CHECK(WriteLightmapTexelMarkFile(TestKey(), marks.View(), bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());
}

TEST(LightmapTexelMarkSetFile_RoundTripIsExact) {
    SystemAllocator allocator;
    LightmapTexelMarkSet set(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(FillSet(set));
    REQUIRE(WriteLightmapTexelMarkSetFile(set, bytes));
    auto read = ReadLightmapTexelMarkSetFile(bytes.View(), allocator);
    REQUIRE(static_cast<bool>(read));
    const LightmapTexelMarkSet& out = read.Value();
    CHECK(out.publishId == set.publishId);
    REQUIRE((out.atlases.Size() == set.atlases.Size() && out.objects.Size() == set.objects.Size()));
    for (usize index = 0; index < set.atlases.Size(); ++index) {
        CHECK(out.atlases[index].texture == set.atlases[index].texture);
        CHECK(out.atlases[index].width == set.atlases[index].width);
        CHECK(out.atlases[index].height == set.atlases[index].height);
        CHECK(IsSame(out.atlases[index].marks.View(), set.atlases[index].marks.View()));
    }

    for (usize index = 0; index < set.objects.Size(); ++index) {
        const LightmapTexelMarkObject& left = out.objects[index];
        const LightmapTexelMarkObject& right = set.objects[index];
        CHECK((left.key == right.key && left.lod == right.lod));
        CHECK(left.emptyTexels == right.emptyTexels);
        CHECK(left.validTexels == right.validTexels);
        CHECK(left.invalidTexels == right.invalidTexels);
    }

    // atlas도 물체도 없는 자료다.
    LightmapTexelMarkSet empty(allocator);
    REQUIRE(WriteLightmapTexelMarkSetFile(empty, bytes));
    auto readEmpty = ReadLightmapTexelMarkSetFile(bytes.View(), allocator);
    REQUIRE(static_cast<bool>(readEmpty));
    CHECK((readEmpty.Value().atlases.IsEmpty() && readEmpty.Value().objects.IsEmpty()));
}

TEST(LightmapTexelMarkSetFile_EveryDamagedByteIsFound) {
    SystemAllocator allocator;
    LightmapTexelMarkSet set(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(FillSet(set));
    REQUIRE(WriteLightmapTexelMarkSetFile(set, bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x01;
        const bool isVersion = index >= VersionBegin && index < VersionEnd;
        CHECK(ReadLightmapTexelMarkSetFile(bytes.View(), allocator).Error() ==
              (isVersion ? ErrorCode::Unsupported : ErrorCode::CorruptData));
        bytes[index] ^= 0x01;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadLightmapTexelMarkSetFile(bytes.View().Left(size), allocator).Error() ==
              ErrorCode::CorruptData);
    }
}

TEST(LightmapTexelMarkSetFile_WriteRejectsWrongData) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    constexpr uint32 Cases = 5;
    for (uint32 index = 0; index < Cases; ++index) {
        LightmapTexelMarkSet set(allocator);
        REQUIRE(FillSet(set));
        switch (index) {
        case 0:
            set.atlases[1].width = 0;
            break;
        case 1:
            REQUIRE(set.atlases[0].marks.TryPopBack());
            break;
        case 2:
            set.atlases[0].marks[0] = LightmapTexelMarkCount;
            break;
        case 3:
            // 같은 물체가 둘이다.
            set.objects[1].lod = 0;
            break;
        default:
            set.objects[2].key.low = 0;
            break;
        }

        CHECK(WriteLightmapTexelMarkSetFile(set, bytes).Error() == ErrorCode::InvalidArgument);
        CHECK(bytes.IsEmpty());
    }
}

TEST(LightmapTexelMarkObject_ShowsMostCommonMark) {
    CHECK(ObjectOf(1, 0, 5, 3, 2).Mark() == LightmapTexelMark::Empty);
    CHECK(ObjectOf(1, 0, 2, 5, 3).Mark() == LightmapTexelMark::Valid);
    CHECK(ObjectOf(1, 0, 2, 3, 5).Mark() == LightmapTexelMark::Invalid);
    // 같으면 문제를 알리는 쪽이다.
    CHECK(ObjectOf(1, 0, 4, 4, 4).Mark() == LightmapTexelMark::Invalid);
    CHECK(ObjectOf(1, 0, 4, 4, 0).Mark() == LightmapTexelMark::Valid);
}

} // namespace rocks::ignis::test::lightmap_texel_mark_file_tests_file
