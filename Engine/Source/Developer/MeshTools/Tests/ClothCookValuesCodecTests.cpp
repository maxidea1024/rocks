#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <MeshTools/Clothing/ClothCookedValuesCodec.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 천 계산 값 byte 시험이다(Docs/Design/ClothSimulation 8.10·8.11절): 천 둘(LOD 둘·하나)의 자기 충돌
// 정점·tether 둘·전환 매핑 둘·퇴화 여부 왕복, 빈 천 목록, 쓰기 인자 오류, 읽기 손상(버전·천 수·
// LOD 수·퇴화 값·매핑 채움·남는 byte·모든 길이로 자름).
using namespace rocks;
namespace cloth_cook_values_codec_tests_file {

namespace {

ClothRenderMapping CodecTestMapping(float value) noexcept {
    ClothRenderMapping mapping;
    mapping.positionBaryCoordsAndDist = Vec4(value, 0.25f, 0.75f, -1.5f);
    mapping.normalBaryCoordsAndDist = Vec4(0.5f, value, 0.5f, 2.0f);
    mapping.tangentBaryCoordsAndDist = Vec4(0.0f, 1.0f, value, 3.0f);
    mapping.sourceIndices[0] = 7;
    mapping.sourceIndices[3] = 0xFFFF;
    mapping.weight = value;
    return mapping;
}

bool SameMapping(const ClothRenderMapping& a, const ClothRenderMapping& b) noexcept {
    for (uint32 slot = 0; slot < ClothRenderMappingIndexSlots; ++slot) {
        if (a.sourceIndices[slot] != b.sourceIndices[slot]) {
            return false;
        }
    }

    return a.positionBaryCoordsAndDist == b.positionBaryCoordsAndDist &&
           a.normalBaryCoordsAndDist == b.normalBaryCoordsAndDist &&
           a.tangentBaryCoordsAndDist == b.tangentBaryCoordsAndDist && a.weight == b.weight;
}

// 천 둘이다(ClothingData는 옮길 수 없어 자리에 두고 포인터 목록을 함께 든다).
struct CodecCloths {
    explicit CodecCloths(Allocator& allocator) noexcept
        : first(allocator), second(allocator), pointers{&first, &second},
          constPointers{&first, &second} {
    }

    Span<ClothingData* const> Mutable() const noexcept {
        return Span<ClothingData* const>(pointers, 2);
    }

    Span<const ClothingData* const> Const() const noexcept {
        return Span<const ClothingData* const>(constPointers, 2);
    }

    ClothingData first;
    ClothingData second;
    ClothingData* pointers[2];
    const ClothingData* constPointers[2];
};

// 천 0: LOD 둘(LOD 0은 자기 충돌 정점 셋·Euclidean tether 둘·묶음 하나·아래 전환 하나, LOD 1은
// geodesic tether 하나·위 전환 둘), 천 1: LOD 하나(모두 빔).
bool FillCodecCloths(Allocator& allocator, CodecCloths& cloths) noexcept {
    ClothingLod lod0(allocator);
    ClothingLod lod1(allocator);
    const int32 vertices[3] = {0, 4, 9};
    return lod0.simMesh.selfCollisionVertices.TryAppend(Span<const int32>(vertices)).IsOk() &&
           lod0.simMesh.euclideanTethers.tethers.TryPushBack(ClothTether{1, 2, 0.5f}).IsOk() &&
           lod0.simMesh.euclideanTethers.tethers.TryPushBack(ClothTether{1, 3, -0.0f}).IsOk() &&
           lod0.simMesh.euclideanTethers.batchStarts.TryPushBack(0).IsOk() &&
           lod0.transitionDownSkinData.TryPushBack(CodecTestMapping(1.0f)).IsOk() &&
           lod1.simMesh.geodesicTethers.tethers.TryPushBack(ClothTether{0, 5, 3.25f}).IsOk() &&
           lod1.simMesh.geodesicTethers.batchStarts.TryPushBack(0).IsOk() &&
           lod1.transitionUpSkinData.TryPushBack(CodecTestMapping(2.0f)).IsOk() &&
           lod1.transitionUpSkinData.TryPushBack(CodecTestMapping(3.0f)).IsOk() &&
           cloths.first.lods.TryPushBack(Move(lod0)).IsOk() &&
           cloths.first.lods.TryPushBack(Move(lod1)).IsOk() &&
           cloths.second.lods.TryPushBack(ClothingLod(allocator)).IsOk();
}

// 같은 모양(천 수·LOD 수)의 빈 쿠킹 천이다(읽기 대상).
bool FillCodecShape(Allocator& allocator, CodecCloths& cloths) noexcept {
    return cloths.first.lods.TryPushBack(ClothingLod(allocator)).IsOk() &&
           cloths.first.lods.TryPushBack(ClothingLod(allocator)).IsOk() &&
           cloths.second.lods.TryPushBack(ClothingLod(allocator)).IsOk();
}

} // namespace

TEST(ClothCookValuesCodec_RoundTrip) {
    SystemAllocator allocator;
    CodecCloths cloths(allocator);
    REQUIRE(FillCodecCloths(allocator, cloths));
    const bool degenerate[2] = {false, true};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteClothCookedValues(cloths.Const(), Span<const bool>(degenerate), bytes));
    // 버전 4 + 천 수 4 + 천 0(LOD 수 4 + LOD 0(정점 4 + 12, tether 4 + 24 + 묶음 4 + 4, geodesic
    // 4 + 4, 위 4, 아래 4 + 64) + LOD 1(정점 4, Euclidean 4 + 4, geodesic 4 + 12 + 4 + 4, 위 4 +
    // 128, 아래 4) + 퇴화 1) + 천 1(LOD 수 4 + LOD(4 × 7) + 퇴화 1).
    constexpr usize Lod0Bytes = 4 + 12 + 4 + 24 + 4 + 4 + 4 + 4 + 4 + 4 + 64;
    constexpr usize Lod1Bytes = 4 + 4 + 4 + 4 + 12 + 4 + 4 + 4 + 128 + 4;
    constexpr usize EmptyLodBytes = 4 * 7;
    CHECK(bytes.Size() == 4 + 4 + (4 + Lod0Bytes + Lod1Bytes + 1) + (4 + EmptyLodBytes + 1));

    CodecCloths read(allocator);
    REQUIRE(FillCodecShape(allocator, read));
    Array<bool> readDegenerate(allocator);
    REQUIRE(ReadClothCookedValues(bytes.View(), read.Mutable(), readDegenerate));
    REQUIRE(readDegenerate.Size() == 2);
    CHECK(!readDegenerate[0] && readDegenerate[1]);
    const ClothingLod& lod0 = read.first.lods[0];
    const ClothingLod& lod1 = read.first.lods[1];
    REQUIRE(lod0.simMesh.selfCollisionVertices.Size() == 3);
    CHECK(lod0.simMesh.selfCollisionVertices[2] == 9);
    REQUIRE(lod0.simMesh.euclideanTethers.tethers.Size() == 2);
    const ClothTether& negativeZero = lod0.simMesh.euclideanTethers.tethers[1];
    // 길이 비트가 그대로다(−0 부호 포함).
    CHECK(negativeZero.kinematicIndex == 1 && negativeZero.dynamicIndex == 3 &&
          platform::BitCast<uint32>(negativeZero.referenceLength) == 0x80000000u);
    CHECK(lod0.simMesh.euclideanTethers.batchStarts.Size() == 1 &&
          lod0.simMesh.geodesicTethers.tethers.IsEmpty() && lod0.transitionUpSkinData.IsEmpty());
    REQUIRE(lod0.transitionDownSkinData.Size() == 1);
    CHECK(SameMapping(lod0.transitionDownSkinData[0], CodecTestMapping(1.0f)));
    REQUIRE(lod1.simMesh.geodesicTethers.tethers.Size() == 1 &&
            lod1.transitionUpSkinData.Size() == 2);
    CHECK(lod1.simMesh.geodesicTethers.tethers[0].referenceLength == 3.25f &&
          lod1.simMesh.euclideanTethers.tethers.IsEmpty());
    CHECK(SameMapping(lod1.transitionUpSkinData[1], CodecTestMapping(3.0f)));
    CHECK(read.second.lods[0].simMesh.selfCollisionVertices.IsEmpty());

    // 다시 쓰면 같은 byte다.
    Array<uint8> again(allocator);
    REQUIRE(WriteClothCookedValues(read.Const(), readDegenerate.View(), again));
    CHECK(again.Size() == bytes.Size() &&
          platform::MemoryEquals(again.Data(), bytes.Data(), bytes.Size()));
}

TEST(ClothCookValuesCodec_EmptyAndWriteErrors) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(WriteClothCookedValues(Span<const ClothingData* const>(), Span<const bool>(), bytes));
    CHECK(bytes.Size() == 8);
    Array<bool> degenerate(allocator);
    REQUIRE(ReadClothCookedValues(bytes.View(), Span<ClothingData* const>(), degenerate));
    CHECK(degenerate.IsEmpty());

    CodecCloths cloths(allocator);
    REQUIRE(FillCodecCloths(allocator, cloths));
    const bool one[1] = {false};
    CHECK(WriteClothCookedValues(cloths.Const(), Span<const bool>(one), bytes).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());
    // null 천.
    const ClothingData* missing[1] = {nullptr};
    CHECK(WriteClothCookedValues(Span<const ClothingData* const>(missing), Span<const bool>(one),
                                 bytes)
              .Error() == ErrorCode::InvalidArgument);
    ClothingData* missingRead[1] = {nullptr};
    CHECK(ReadClothCookedValues(bytes.View(), Span<ClothingData* const>(missingRead), degenerate)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookValuesCodec_RejectsCorruptBytes) {
    SystemAllocator allocator;
    CodecCloths cloths(allocator);
    REQUIRE(FillCodecCloths(allocator, cloths));
    const bool degenerate[2] = {true, false};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteClothCookedValues(cloths.Const(), Span<const bool>(degenerate), bytes));

    const auto rejects = [&](auto&& mutate) {
        Array<uint8> broken(allocator);
        CHECK(broken.TryAppend(bytes.View()));
        mutate(broken);
        CodecCloths shape(allocator);
        CHECK(FillCodecShape(allocator, shape));
        Array<bool> out(allocator);
        return ReadClothCookedValues(broken.View(), shape.Mutable(), out).Error() ==
               ErrorCode::CorruptData;
    };

    CHECK(rejects([](Array<uint8>& b) { b[0] = 2; }));
    CHECK(rejects([](Array<uint8>& b) { b[4] = 3; }));
    CHECK(rejects([](Array<uint8>& b) { b[8] = 1; }));
    // 천 1의 퇴화 값(마지막 byte)이 0·1이 아니다.
    CHECK(rejects([](Array<uint8>& b) { b[b.Size() - 1] = 2; }));
    CHECK(rejects([](Array<uint8>& b) { (void)b.TryPushBack(0); }));
    // 천 0 LOD 0의 자기 충돌 정점 수(offset 12)를 남은 byte보다 크게 한다.
    CHECK(rejects([](Array<uint8>& b) { b[12 + 3] = 0x7F; }));
    // 천 0 LOD 0 아래 전환 매핑의 채움(매핑 끝 4 byte)이 0이 아니다. 매핑은 LOD 0의 목록 뒤(
    // 절대 offset 12 + 16 + 28 + 8 + 8 + 4 + 4 = 80부터 64 byte)이다.
    CHECK(rejects([](Array<uint8>& b) { b[80 + 63] = 1; }));
    // 천 수·LOD 수가 쿠킹 천과 다르다.
    ClothingData lone(allocator);
    ClothingData* fewer[1] = {&lone};
    Array<bool> out(allocator);
    CHECK(ReadClothCookedValues(bytes.View(), Span<ClothingData* const>(fewer), out).Error() ==
          ErrorCode::CorruptData);
    CodecCloths shape(allocator);
    REQUIRE(FillCodecShape(allocator, shape));
    REQUIRE(shape.second.lods.TryPushBack(ClothingLod(allocator)));
    CHECK(ReadClothCookedValues(bytes.View(), shape.Mutable(), out).Error() ==
          ErrorCode::CorruptData);

    // 모든 길이로 자르면 CorruptData다.
    for (usize size = 0; size < bytes.Size(); ++size) {
        CodecCloths cut(allocator);
        REQUIRE(FillCodecShape(allocator, cut));
        CHECK(ReadClothCookedValues(Span<const uint8>(bytes.Data(), size), cut.Mutable(), out)
                  .Error() == ErrorCode::CorruptData);
    }
}

} // namespace cloth_cook_values_codec_tests_file
