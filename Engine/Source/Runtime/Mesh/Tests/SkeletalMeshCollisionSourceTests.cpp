#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/SkeletalMesh/SkeletalMeshCollisionSource.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Mesh/Tests/SkinnedLodTestBytes.h>
#include <TestSupport/Test.h>

// 스킨 메시 per-poly 충돌 원천 시험이다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a): 위치, v0·v1을
// 바꾼 index 순서(16·32비트), 섹션 머티리얼 슬롯, bone map으로 푼 영향 번호(8·16비트 번호),
// 형식 합으로 나눈 가중치(8·16비트), 가중치 0 칸은 뼈 0, 오류(빈 data·슬롯 번호 범위).
using namespace rocks;
namespace skeletal_mesh_collision_source_tests_file {

// 천 없는 메시의 천 데이터다(렌더 검증 인자 — Docs/Design/ClothSimulation 7.7.4절).
const StructRefArray<ClothingData>& NoClothing() noexcept {
    static SystemAllocator allocator;
    static const StructRefArray<ClothingData> empty(allocator);
    return empty;
}

using mesh_test::SkinnedLodBytesShape;

// UShort4 영향 번호를 쓰는 bone map 크기다(8비트 한도 256 넘음).
constexpr usize WideBoneMapSize = 300;

struct Lod {
    explicit Lod(const SkinnedLodBytesShape& shape) noexcept
        : data(allocator), bytes(allocator), source(allocator) {
        SkinnedRenderLod lod(allocator);
        built = mesh_test::BuildSkinnedLodBytes(lod, bytes, shape) &&
                data.lods.TryPushBack(Move(lod)).IsOk();
        data.box = Box<double>(Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0));
        data.sphereRadius = 2.0;
        built = built &&
                ValidateSkeletalMeshRenderData(data, shape.boneMapBase + shape.boneMapSize,
                                               NoClothing())
                    .IsOk() &&
                ValidateSkinnedRenderLodBulk(data.lods[0], 0, NoClothing(), bytes.View()).IsOk();
    }

    SkinnedRenderLod& Get() noexcept {
        return data.lods[0];
    }

    SystemAllocator allocator;
    SkeletalMeshRenderData data;
    Array<uint8> bytes;
    SkeletalMeshPerPolySource source;
    bool built = false;
};

// 꺼낸 원천이 도우미 LOD 값과 같은지 본다(무거운·가벼운 가중치 합은 형식 합).
bool Matches(const SkeletalMeshPerPolySource& source, const SkinnedLodBytesShape& shape) noexcept {
    using namespace mesh_test;
    if (source.vertices.Size() != SkinnedLodTestVertices ||
        source.influencesPerVertex != shape.influences) {
        return false;
    }

    for (uint32 vertex = 0; vertex < SkinnedLodTestVertices; ++vertex) {
        const Vec3d expected(SkinnedLodTestPosition(vertex, 0), SkinnedLodTestPosition(vertex, 1),
                             SkinnedLodTestPosition(vertex, 2));
        if (!(source.vertices[vertex] == expected)) {
            return false;
        }
    }

    // 섹션 순서로 v0·v1을 바꾼다: {0, 1, 2} → {1, 0, 2}, {2, 1, 3} → {1, 2, 3}.
    uint32 flipped[SkinnedLodTestIndexCount];
    SkinnedLodTestFlippedIndices(shape, flipped);
    if (source.indices.Size() != SkinnedLodTestIndexCount ||
        source.materialSlots.Size() != SkinnedLodTestTriangleCount) {
        return false;
    }

    for (usize at = 0; at < SkinnedLodTestIndexCount; ++at) {
        if (source.indices[at] != flipped[at]) {
            return false;
        }
    }

    for (usize section = 0; section < SkinnedLodTestTriangleCount; ++section) {
        if (source.materialSlots[section] != SkinnedLodTestMaterials[section]) {
            return false;
        }
    }

    const auto total = static_cast<float>(shape.wideWeights ? BoneWeightTotal : SkinWeightTotal8);
    const float heavy = (shape.wideWeights ? SkinnedLodTestHeavy16 : SkinnedLodTestHeavy8) / total;
    const float light = (shape.wideWeights ? SkinnedLodTestLight16 : SkinnedLodTestLight8) / total;
    // 칸 0 = 마지막 칸 → 뼈 base + size - 1, 칸 1 = 칸 0 → 뼈 base, 나머지 = 가중치 0 → 뼈 0(bone
    // map이 주는 base가 아님).
    const auto last = static_cast<uint16>(shape.boneMapBase + shape.boneMapSize - 1);
    const usize slots = static_cast<usize>(SkinnedLodTestVertices) * shape.influences;
    if (source.influenceBones.Size() != slots || source.influenceWeights.Size() != slots) {
        return false;
    }

    for (usize at = 0; at < slots; ++at) {
        const usize slot = at % shape.influences;
        const uint16 bone = slot == 0 ? last : slot == 1 ? shape.boneMapBase : uint16{0};
        const float weight = slot == 0 ? heavy : slot == 1 ? light : 0.0f;
        if (source.influenceBones[at] != bone || source.influenceWeights[at] != weight) {
            return false;
        }
    }

    return true;
}

// 9.9.1절: 위치·index 순서·슬롯·영향을 형식마다(기본, 32비트 index와 16비트 가중치, 16비트 영향
// 번호, 영향 8칸, 섹션이 index 순서와 반대 — firstIndex를 따른다) 꺼낸다. 같은 out에 다시 꺼내면
// 앞 값을 지운다.
TEST(SkeletalMeshCollisionSource_Extract) {
    SkinnedLodBytesShape wide;
    wide.wideIndices = true;
    wide.wideWeights = true;
    SkinnedLodBytesShape manyBones;
    manyBones.boneMapSize = WideBoneMapSize;
    SkinnedLodBytesShape eight;
    eight.influences = MeshCookedInfluencesHigh;
    SkinnedLodBytesShape reversed;
    reversed.reversedSections = true;
    const SkinnedLodBytesShape shapes[] = {SkinnedLodBytesShape{}, wide, manyBones, eight,
                                           reversed};
    for (const SkinnedLodBytesShape& shape : shapes) {
        Lod lod(shape);
        REQUIRE(lod.built);
        REQUIRE(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source));
        CHECK(Matches(lod.source, shape));
        REQUIRE(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source));
        CHECK(Matches(lod.source, shape));
    }
}

// 9.9.1절 오류: 빈 data·크기가 bulk 참조와 다른 data·bulk 없는 LOD는 InvalidArgument, uint16 밖
// 섹션 슬롯은 CorruptData.
TEST(SkeletalMeshCollisionSource_Errors) {
    Lod lod(SkinnedLodBytesShape{});
    REQUIRE(lod.built);
    CHECK(ExtractSkeletalMeshPerPolySource(lod.Get(), Span<const uint8>(), lod.source).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(lod.source.vertices.IsEmpty() && lod.source.indices.IsEmpty());
    CHECK(ExtractSkeletalMeshPerPolySource(
              lod.Get(), Span<const uint8>(lod.bytes.Data(), lod.bytes.Size() - 1), lod.source)
              .Error() == ErrorCode::InvalidArgument);
    const BulkDataRef data = lod.Get().data;
    lod.Get().data = BulkDataRef{};
    CHECK(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source).Error() ==
          ErrorCode::InvalidArgument);
    lod.Get().data = data;
    lod.Get().sections[1].materialIndex = uint32{NumericLimits<uint16>::Max()} + 1;
    CHECK(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source).Error() ==
          ErrorCode::CorruptData);
    lod.Get().sections[1].materialIndex = NumericLimits<uint16>::Max();
    REQUIRE(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source));
    CHECK(lod.source.materialSlots[1] == NumericLimits<uint16>::Max());
}

} // namespace skeletal_mesh_collision_source_tests_file
