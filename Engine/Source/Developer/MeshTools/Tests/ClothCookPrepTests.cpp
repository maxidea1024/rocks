#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>

#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>
#include <MeshTools/Clothing/ClothBoneCook.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>
#include <TestSupport/Test.h>

// 천 쿠킹의 싼 계산 시험이다(Docs/Design/ClothSimulation 8.3절 1–5·8.8절): weight map 밀어
// 넣기(켜짐· 꺼짐, 같은 대상 둘, None, 값 수 오류, 대상 오름차순), bone 정규화(중간 0 가중), 사용
// 본 번호(없는 이름), 기준 본(공통 조상·가중 본 하나·가중 없음·LOD 합집합·첫 0 가중에서 멈춤), 고정
// 정점 수(1e-8 경계·map 없음).
using namespace rocks;
namespace cloth_cook_prep_tests_file {

using namespace rocks::skinned_mesh_test;

namespace {

template <usize Count>
bool AddMap(Array<ClothWeightMap>& maps, ClothWeightTarget target, bool enabled,
            const float (&values)[Count]) noexcept {
    ClothWeightMap map(maps.GetAllocator());
    map.target = target;
    map.enabled = enabled;
    for (const float value : values) {
        if (!map.values.TryPushBack(value)) {
            return false;
        }
    }

    return maps.TryPushBack(Move(map)).IsOk();
}

template <usize Count>
bool SameValues(const ClothTargetWeights& map, const float (&values)[Count]) noexcept {
    if (map.values.Size() != Count) {
        return false;
    }

    usize index = 0;
    for (const float value : values) {
        if (map.values[index++] != value) {
            return false;
        }
    }

    return true;
}

// 본 0(루트) ← 1 ← {2, 3}, 0 ← 4 계층이다.
bool BuildTree(SkinFixture& fixture, BoneHierarchy& bones) noexcept {
    const int32 parents[5] = {NoParentBone, 0, 1, 1, 0};
    for (const int32 parent : parents) {
        if (!AddBone(fixture.names, bones, parent, animation_test::PoseFor(0))) {
            return false;
        }
    }

    return true;
}

template <usize SlotCount, usize WeightCount>
ClothVertexBones Influences(const uint16 (&slots)[SlotCount],
                            const float (&weights)[WeightCount]) noexcept {
    ClothVertexBones vertex;
    uint32 index = 0;
    for (const uint16 slot : slots) {
        vertex.boneIndices[index++] = slot;
    }

    vertex.influenceCount = index;
    index = 0;
    for (const float weight : weights) {
        vertex.boneWeights[index++] = weight;
    }

    return vertex;
}

template <usize Count>
bool AddLod(Array<ClothingLod>& lods, const ClothVertexBones (&vertices)[Count]) noexcept {
    ClothingLod lod(lods.GetAllocator());
    for (const ClothVertexBones& vertex : vertices) {
        if (!lod.simMesh.boneData.TryPushBack(vertex)) {
            return false;
        }
    }

    return lods.TryPushBack(Move(lod)).IsOk();
}

} // namespace

TEST(ClothCookPrep_WeightMapPushOrderAndOverrides) {
    SystemAllocator allocator;
    Array<ClothWeightMap> painted(allocator);
    REQUIRE(AddMap(painted, ClothWeightTarget::TetherEndsMask, true, {0.0f, 1.0f}));
    REQUIRE(AddMap(painted, ClothWeightTarget::MaxDistance, true, {1.0f, 2.0f}));
    // 꺼진 map은 값 수가 달라도 무시한다.
    REQUIRE(AddMap(painted, ClothWeightTarget::MaxDistance, false, {9.0f}));
    REQUIRE(AddMap(painted, ClothWeightTarget::Drag, true, {3.0f, 4.0f}));
    // 대상 None은 켜져 있어도(값 수가 달라도) 건너뛴다.
    REQUIRE(AddMap(painted, ClothWeightTarget::None, true, {5.0f}));
    // 같은 대상의 뒤 것이 이긴다.
    REQUIRE(AddMap(painted, ClothWeightTarget::MaxDistance, true, {7.0f, 8.0f}));

    Array<ClothTargetWeights> pushed(allocator);
    REQUIRE(PushClothWeightMaps(painted.View(), 2, pushed));
    REQUIRE(pushed.Size() == 3);
    CHECK(pushed[0].target == ClothWeightTarget::MaxDistance);
    CHECK(SameValues(pushed[0], {7.0f, 8.0f}));
    CHECK(pushed[1].target == ClothWeightTarget::Drag);
    CHECK(SameValues(pushed[1], {3.0f, 4.0f}));
    CHECK(pushed[2].target == ClothWeightTarget::TetherEndsMask);
    CHECK(SameValues(pushed[2], {0.0f, 1.0f}));

    CHECK(FindClothWeightMap(pushed.View(), ClothWeightTarget::Drag) == &pushed[1]);
    CHECK(FindClothWeightMap(pushed.View(), ClothWeightTarget::Lift) == nullptr);

    // 다시 부르면 앞 결과를 비운다.
    Array<ClothWeightMap> none(allocator);
    REQUIRE(PushClothWeightMaps(none.View(), 2, pushed));
    CHECK(pushed.IsEmpty());
}

TEST(ClothCookPrep_WeightMapPushRejectsValueCount) {
    SystemAllocator allocator;
    Array<ClothWeightMap> painted(allocator);
    REQUIRE(AddMap(painted, ClothWeightTarget::Lift, true, {1.0f, 2.0f, 3.0f}));
    Array<ClothTargetWeights> pushed(allocator);
    const Result<void> result = PushClothWeightMaps(painted.View(), 2, pushed);
    REQUIRE(!result);
    CHECK(result.Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookPrep_NormalizeBonesStopsAtZeroWeight) {
    ClothVertexBones vertices[2] = {Influences({1, 2, 3, 4}, {0.5f, 0.5f, 0.0f, 0.3f}),
                                    Influences({0}, {1.0f})};
    REQUIRE(NormalizeClothBoneData(Span<ClothVertexBones>(vertices, 2)));
    CHECK(vertices[0].influenceCount == 2);
    CHECK(vertices[0].boneIndices[0] == 1);
    CHECK(vertices[0].boneIndices[1] == 2);
    CHECK(vertices[0].boneWeights[1] == 0.5f);
    for (uint32 slot = 2; slot < ClothMaxBoneInfluences; ++slot) {
        CHECK(vertices[0].boneIndices[slot] == ClothUnusedBoneSlot);
        CHECK(vertices[0].boneWeights[slot] == 0.0f);
    }

    CHECK(vertices[1].influenceCount == 1);

    ClothVertexBones tooMany;
    tooMany.influenceCount = ClothMaxBoneInfluences + 1;
    const Result<void> rejected = NormalizeClothBoneData(Span<ClothVertexBones>(&tooMany, 1));
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(ClothCookPrep_UsedBonesMissingNameMapsToRoot) {
    SkinFixture fixture;
    REQUIRE(fixture.ready);
    BoneHierarchy bones(fixture.allocator);
    REQUIRE(BuildTree(fixture, bones));
    auto missingName = fixture.names.TryIntern("NoSuchBone");
    REQUIRE(missingName);

    const Name used[3] = {bones.bones[2].name, missingName.Value(), bones.bones[4].name};
    Array<int32> indices(fixture.allocator);
    auto missing = ResolveClothUsedBones(Span<const Name>(used, 3), bones, indices);
    REQUIRE(missing);
    CHECK(missing.Value() == 1);
    REQUIRE(indices.Size() == 3);
    CHECK(indices[0] == 2);
    CHECK(indices[1] == 0);
    CHECK(indices[2] == 4);
}

TEST(ClothCookPrep_ReferenceBone) {
    SkinFixture fixture;
    REQUIRE(fixture.ready);
    BoneHierarchy bones(fixture.allocator);
    REQUIRE(BuildTree(fixture, bones));
    // 칸 번호 → 메시 본: 0 → 2, 1 → 3, 2 → 4.
    const int32 used[3] = {2, 3, 4};
    const Span<const int32> usedView(used, 3);

    // 가지 둘(2·3)의 공통 조상은 1이다.
    {
        Array<ClothingLod> lods(fixture.allocator);
        REQUIRE(AddLod(lods, {Influences({0, 1}, {0.5f, 0.5f})}));
        auto reference = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(reference);
        CHECK(reference.Value() == 1);
    }

    // 가중 본 하나면 그 본이다. 첫 0 가중 뒤 칸(본 4)은 보지 않는다.
    {
        Array<ClothingLod> lods(fixture.allocator);
        REQUIRE(AddLod(lods, {Influences({1, 0, 2}, {1.0f, 0.0f, 0.5f})}));
        auto reference = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(reference);
        CHECK(reference.Value() == 3);
    }

    // 가중 없음(문턱 1e-8 이하)은 0이다.
    {
        Array<ClothingLod> lods(fixture.allocator);
        REQUIRE(AddLod(lods, {Influences({0}, {ClothWeightedBoneThreshold})}));
        auto reference = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(reference);
        CHECK(reference.Value() == 0);
    }

    // LOD 사이 합집합: LOD 0만이면 2, LOD 1(본 3)을 더하면 1, 본 4까지면 0이다.
    {
        Array<ClothingLod> lods(fixture.allocator);
        REQUIRE(AddLod(lods, {Influences({0}, {1.0f})}));
        auto single = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(single);
        CHECK(single.Value() == 2);
        REQUIRE(AddLod(lods, {Influences({1}, {1.0f})}));
        auto both = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(both);
        CHECK(both.Value() == 1);
        REQUIRE(AddLod(lods, {Influences({2}, {1.0f})}));
        auto all = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(all);
        CHECK(all.Value() == 0);
    }

    // 칸 번호가 usedBoneIndices 밖이면 InvalidArgument다.
    {
        Array<ClothingLod> lods(fixture.allocator);
        REQUIRE(AddLod(lods, {Influences({3}, {1.0f})}));
        auto reference = ClothReferenceBone(lods.View(), usedView, bones, fixture.allocator);
        REQUIRE(!reference);
        CHECK(reference.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(ClothCookPrep_FixedVertexCount) {
    SystemAllocator allocator;
    Array<ClothTargetWeights> maps(allocator);
    CHECK(CountClothFixedVertices(maps.View()) == 0);

    ClothTargetWeights drag(allocator);
    drag.target = ClothWeightTarget::Drag;
    REQUIRE(drag.values.TryPushBack(0.0f));
    REQUIRE(maps.TryPushBack(Move(drag)));
    // MaxDistance map이 없으면 0이다.
    CHECK(CountClothFixedVertices(maps.View()) == 0);

    ClothTargetWeights maxDistance(allocator);
    maxDistance.target = ClothWeightTarget::MaxDistance;
    const float belowThreshold = 0.99e-8f;
    for (const float value : {0.0f, ClothFixedVertexThreshold, belowThreshold, 1.0f}) {
        REQUIRE(maxDistance.values.TryPushBack(value));
    }

    REQUIRE(maps.TryInsert(Move(maxDistance), 0));
    CHECK(CountClothFixedVertices(maps.View()) == 2);
}

} // namespace cloth_cook_prep_tests_file
