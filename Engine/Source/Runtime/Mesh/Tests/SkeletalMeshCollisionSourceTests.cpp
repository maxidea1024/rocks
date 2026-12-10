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
        built =
            built &&
            ValidateSkeletalMeshRenderData(data, shape.boneMapBase + shape.boneMapSize).IsOk() &&
            ValidateSkinnedRenderLodBulk(data.lods[0], 0, bytes.View()).IsOk();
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
        source.influencesPerVertex != SkinnedLodTestInfluences) {
        return false;
    }

    for (uint32 vertex = 0; vertex < SkinnedLodTestVertices; ++vertex) {
        const Vec3d expected(SkinnedLodTestPosition(vertex, 0), SkinnedLodTestPosition(vertex, 1),
                             SkinnedLodTestPosition(vertex, 2));
        if (!(source.vertices[vertex] == expected)) {
            return false;
        }
    }

    // v0·v1을 바꾼다: {0, 1, 2} → {1, 0, 2}, {2, 1, 3} → {1, 2, 3}.
    const uint32 flipped[] = {1, 0, 2, 1, 2, 3};
    if (source.indices.Size() != 6 || source.materialSlots.Size() != 2) {
        return false;
    }

    for (usize at = 0; at < 6; ++at) {
        if (source.indices[at] != flipped[at]) {
            return false;
        }
    }

    if (source.materialSlots[0] != SkinnedLodTestMaterials[0] ||
        source.materialSlots[1] != SkinnedLodTestMaterials[1]) {
        return false;
    }

    const float total = shape.wideWeights ? 65535.0f : 255.0f;
    const float heavy = (shape.wideWeights ? SkinnedLodTestHeavy16 : SkinnedLodTestHeavy8) / total;
    const float light = (shape.wideWeights ? SkinnedLodTestLight16 : SkinnedLodTestLight8) / total;
    // 칸 0 = 마지막 칸 → 뼈 base + size - 1, 칸 1 = 칸 0 → 뼈 base, 칸 2·3 = 가중치 0 → 뼈 0(bone
    // map이 주는 base가 아님).
    const auto last = static_cast<uint16>(shape.boneMapBase + shape.boneMapSize - 1);
    const uint16 bones[] = {last, shape.boneMapBase, 0, 0};
    const float weights[] = {heavy, light, 0.0f, 0.0f};
    const usize slots = static_cast<usize>(SkinnedLodTestVertices) * SkinnedLodTestInfluences;
    if (source.influenceBones.Size() != slots || source.influenceWeights.Size() != slots) {
        return false;
    }

    for (usize at = 0; at < slots; ++at) {
        const usize slot = at % SkinnedLodTestInfluences;
        if (source.influenceBones[at] != bones[slot] ||
            source.influenceWeights[at] != weights[slot]) {
            return false;
        }
    }

    return true;
}

// 9.9.1절: 위치·index 순서·슬롯·영향을 형식 셋(기본, 32비트 index와 16비트 가중치, 16비트 영향
// 번호)으로 꺼낸다. 같은 out에 다시 꺼내면 앞 값을 지운다.
TEST(SkeletalMeshCollisionSource_Extract) {
    SkinnedLodBytesShape wide;
    wide.wideIndices = true;
    wide.wideWeights = true;
    SkinnedLodBytesShape manyBones;
    manyBones.boneMapSize = WideBoneMapSize;
    const SkinnedLodBytesShape shapes[] = {SkinnedLodBytesShape{}, wide, manyBones};
    for (const SkinnedLodBytesShape& shape : shapes) {
        Lod lod(shape);
        REQUIRE(lod.built);
        REQUIRE(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source));
        CHECK(Matches(lod.source, shape));
        REQUIRE(ExtractSkeletalMeshPerPolySource(lod.Get(), lod.bytes.View(), lod.source));
        CHECK(Matches(lod.source, shape));
    }
}

// 9.9.1절 오류: 빈 data·bulk 없는 LOD는 InvalidArgument, uint16 밖 섹션 슬롯은 CorruptData.
TEST(SkeletalMeshCollisionSource_Errors) {
    Lod lod(SkinnedLodBytesShape{});
    REQUIRE(lod.built);
    CHECK(ExtractSkeletalMeshPerPolySource(lod.Get(), Span<const uint8>(), lod.source).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(lod.source.vertices.IsEmpty() && lod.source.indices.IsEmpty());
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
