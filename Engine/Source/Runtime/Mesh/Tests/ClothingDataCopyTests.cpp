#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingDataCopy.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingSimulationView.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 천 데이터 복사 시험이다(Docs/Design/ClothSimulation 13.3.13절): 실행 칸이 모두 같고, 원본을
// 바꿔도 사본이 그대로이며, physicsAsset은 빈다. 실행 사본(CopyClothingSimulationData)도 같은 칸이
// 같고 n번째 할당 실패가 OutOfMemory다(개정 89 — CXD52).
using namespace rocks;

namespace clothing_data_copy_tests_file {

namespace {

// 칸마다 다른 값을 넣은 천 데이터다(LOD 둘). ClothingData·ClothingSimulationData 둘 다 채운다.
template <class Cloth>
bool CopyTestCloth(Cloth& data, Allocator& allocator, NamePool& names) noexcept {
    data.name = names.TryIntern("Cape").Value();
    data.config.dampingCoefficient = 0.25f;
    data.config.useCcd = true;
    data.referenceBoneIndex = 3;
    const int32 lodMap[] = {0, 1, ClothNoLod};
    const int32 bones[] = {3, 5};
    if (!data.lodMap.TryAppend(Span<const int32>(lodMap)) ||
        !data.usedBoneIndices.TryAppend(Span<const int32>(bones)) ||
        !data.usedBoneNames.TryPushBack(names.TryIntern("Spine").Value()) ||
        !data.usedBoneNames.TryPushBack(names.TryIntern("Neck").Value())) {
        return false;
    }

    for (int32 index = 0; index < 2; ++index) {
        auto lod = data.lods.TryEmplaceBack(allocator);
        if (!lod) {
            return false;
        }

        ClothingLod& value = *lod.Value();
        value.useMultipleInfluences = index == 1;
        value.skinningKernelRadius = 50.0f + static_cast<float>(index);
        value.smoothTransition = index == 0;
        ClothSimMesh& sim = value.simMesh;
        const float offset = static_cast<float>(index);
        const Vec3 positions[] = {Vec3(offset, 0.0f, 0.0f), Vec3(1.0f, offset, 0.0f),
                                  Vec3(0.0f, 1.0f, offset)};
        const uint32 indices[] = {0, 1, 2};
        const int32 self[] = {0, 2};
        if (!sim.positions.TryAppend(Span<const Vec3>(positions)) ||
            !sim.normals.TryAppend(Span<const Vec3>(positions)) ||
            !sim.indices.TryAppend(Span<const uint32>(indices)) ||
            !sim.selfCollisionVertices.TryAppend(Span<const int32>(self))) {
            return false;
        }

        ClothVertexBones influence;
        influence.influenceCount = 1;
        influence.boneWeights[0] = 1.0f;
        for (usize vertex = 0; vertex < 3; ++vertex) {
            if (!sim.boneData.TryPushBack(influence)) {
                return false;
            }
        }

        auto weights = sim.weightMaps.TryEmplaceBack(allocator);
        if (!weights) {
            return false;
        }

        weights.Value()->target = ClothWeightTarget::MaxDistance;
        const float distances[] = {0.0f, 2.0f + offset, 3.0f};
        if (!weights.Value()->values.TryAppend(Span<const float>(distances))) {
            return false;
        }

        ClothTether tether;
        tether.kinematicIndex = 0;
        tether.dynamicIndex = 1 + index;
        tether.referenceLength = 4.0f;
        if (!sim.euclideanTethers.tethers.TryPushBack(tether) ||
            !sim.euclideanTethers.batchStarts.TryPushBack(0) ||
            !sim.geodesicTethers.tethers.TryPushBack(tether)) {
            return false;
        }

        sim.maxBoneWeights = 4 + index;
        sim.fixedVertexCount = 1;
        ClothRenderMapping mapping;
        mapping.weight = 0.5f + offset;
        if (!value.transitionUpSkinData.TryPushBack(mapping) ||
            !value.transitionDownSkinData.TryPushBack(mapping) ||
            !value.transitionDownSkinData.TryPushBack(mapping)) {
            return false;
        }
    }

    return true;
}

template <class T>
bool CopyTestSameBytes(Span<const T> a, Span<const T> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    const auto* left = reinterpret_cast<const uint8*>(a.Data());
    const auto* right = reinterpret_cast<const uint8*>(b.Data());
    for (usize index = 0; index < a.Size() * sizeof(T); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

template <class Copy>
bool CopyTestSame(const ClothingData& a, const Copy& b) noexcept {
    if (a.name != b.name || a.referenceBoneIndex != b.referenceBoneIndex ||
        a.config.dampingCoefficient != b.config.dampingCoefficient ||
        a.config.useCcd != b.config.useCcd || a.lods.Size() != b.lods.Size() ||
        !CopyTestSameBytes(a.lodMap.View(), b.lodMap.View()) ||
        !CopyTestSameBytes(a.usedBoneIndices.View(), b.usedBoneIndices.View()) ||
        a.usedBoneNames.Size() != b.usedBoneNames.Size()) {
        return false;
    }

    for (usize index = 0; index < a.usedBoneNames.Size(); ++index) {
        if (a.usedBoneNames[index] != b.usedBoneNames[index]) {
            return false;
        }
    }

    for (usize index = 0; index < a.lods.Size(); ++index) {
        const ClothingLod& left = a.lods[index];
        const ClothingLod& right = b.lods[index];
        const ClothSimMesh& l = left.simMesh;
        const ClothSimMesh& r = right.simMesh;
        if (left.useMultipleInfluences != right.useMultipleInfluences ||
            left.skinningKernelRadius != right.skinningKernelRadius ||
            left.smoothTransition != right.smoothTransition ||
            !CopyTestSameBytes(left.transitionUpSkinData.View(),
                               right.transitionUpSkinData.View()) ||
            !CopyTestSameBytes(left.transitionDownSkinData.View(),
                               right.transitionDownSkinData.View()) ||
            !CopyTestSameBytes(l.positions.View(), r.positions.View()) ||
            !CopyTestSameBytes(l.normals.View(), r.normals.View()) ||
            !CopyTestSameBytes(l.indices.View(), r.indices.View()) ||
            !CopyTestSameBytes(l.boneData.View(), r.boneData.View()) ||
            !CopyTestSameBytes(l.selfCollisionVertices.View(), r.selfCollisionVertices.View()) ||
            !CopyTestSameBytes(l.euclideanTethers.tethers.View(),
                               r.euclideanTethers.tethers.View()) ||
            !CopyTestSameBytes(l.euclideanTethers.batchStarts.View(),
                               r.euclideanTethers.batchStarts.View()) ||
            !CopyTestSameBytes(l.geodesicTethers.tethers.View(),
                               r.geodesicTethers.tethers.View()) ||
            l.maxBoneWeights != r.maxBoneWeights || l.fixedVertexCount != r.fixedVertexCount ||
            l.weightMaps.Size() != r.weightMaps.Size()) {
            return false;
        }

        for (usize map = 0; map < l.weightMaps.Size(); ++map) {
            if (l.weightMaps[map].target != r.weightMaps[map].target ||
                !CopyTestSameBytes(l.weightMaps[map].values.View(),
                                   r.weightMaps[map].values.View())) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(ClothingDataCopy_CopiesRuntimeFields) {
    SystemAllocator allocator;
    ClothingData source(allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    REQUIRE(CopyTestCloth(source, allocator, names));
    ClothingData copy(allocator);
    // 이미 찬 사본도 먼저 비운다.
    REQUIRE(CopyTestCloth(copy, allocator, names));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(source.lods[0].simMesh.colors.TryPushBack(Color::White()));
#endif
    REQUIRE(CopyClothingData(source, copy));
    CHECK(CopyTestSame(source, copy));
#if ROCKS_WITH_EDITOR_DATA
    // 편집 칸(정점 색)은 옮기지 않는다.
    CHECK(copy.lods[0].simMesh.colors.IsEmpty());
#endif
    CHECK(copy.lods.Size() == 2);
    CHECK(copy.physicsAsset.Handle().IsNull());

    // 원본을 바꿔도 사본은 그대로다(깊은 복사).
    source.lods[0].simMesh.positions[0] = Vec3(9.0f, 9.0f, 9.0f);
    source.lods[1].simMesh.weightMaps[0].values[1] = 77.0f;
    source.lodMap[0] = ClothNoLod;
    CHECK(copy.lods[0].simMesh.positions[0] == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(copy.lods[1].simMesh.weightMaps[0].values[1] == 3.0f);
    CHECK(copy.lodMap[0] == 0);
    CHECK(!CopyTestSame(source, copy));
}

TEST(ClothingDataCopy_SimulationCopyMatches) {
    SystemAllocator allocator;
    ClothingData source(allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    REQUIRE(CopyTestCloth(source, allocator, names));
    ClothingSimulationData copy(allocator);
    // 이미 찬 사본도 먼저 비운다.
    REQUIRE(CopyTestCloth(copy, allocator, names));
    REQUIRE(CopyClothingSimulationData(source, copy));
    CHECK(CopyTestSame(source, copy));
    CHECK(copy.lods.Size() == 2);

    // 원본을 바꿔도 사본은 그대로다(깊은 복사).
    source.lods[0].simMesh.positions[0] = Vec3(9.0f, 9.0f, 9.0f);
    source.lods[1].transitionUpSkinData[0].weight = 8.0f;
    source.usedBoneIndices[1] = 7;
    CHECK(copy.lods[0].simMesh.positions[0] == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(copy.lods[1].transitionUpSkinData[0].weight == 1.5f);
    CHECK(copy.usedBoneIndices[1] == 5);
    CHECK(!CopyTestSame(source, copy));
}

TEST(ClothingDataCopy_SimulationViewPointsAtSource) {
    SystemAllocator allocator;
    ClothingData asset(allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    REQUIRE(CopyTestCloth(asset, allocator, names));
    ClothingSimulationData copy(allocator);
    REQUIRE(CopyClothingSimulationData(asset, copy));

    // 두 형식 모두 암묵 변환되고 원본 칸을 가리킨다(복사하지 않는다).
    const ClothingSimulationView fromAsset = asset;
    CHECK(fromAsset.config == &asset.config && fromAsset.sharedConfig == &asset.sharedConfig);
    CHECK(fromAsset.lods.Data() == asset.lods.Data() && fromAsset.lods.Size() == 2);
    CHECK(fromAsset.lodMap.Data() == asset.lodMap.Data() && fromAsset.lodMap.Size() == 3);
    CHECK(fromAsset.usedBoneIndices.Data() == asset.usedBoneIndices.Data());
    CHECK(fromAsset.referenceBoneIndex == 3);
    const ClothingSimulationView fromCopy = copy;
    CHECK(fromCopy.config == &copy.config && fromCopy.sharedConfig == &copy.sharedConfig);
    CHECK(fromCopy.lods.Data() == copy.lods.Data() && fromCopy.lods.Size() == 2);
    CHECK(fromCopy.lodMap.Data() == copy.lodMap.Data());
    CHECK(fromCopy.usedBoneIndices.Data() == copy.usedBoneIndices.Data());
    CHECK(fromCopy.referenceBoneIndex == 3);
    const ClothingSimulationView empty;
    CHECK(empty.config == nullptr && empty.sharedConfig == nullptr && empty.lods.IsEmpty());
}

TEST(ClothingDataCopy_SimulationCopyAllocationFailures) {
    SystemAllocator allocator;
    ClothingData source(allocator);
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    REQUIRE(CopyTestCloth(source, allocator, names));
    test::NFailAllocator failing(allocator);
    uint64 attempts = 0;
    {
        ClothingSimulationData copy(failing);
        REQUIRE(CopyClothingSimulationData(source, copy));
        attempts = failing.Attempts();
    }

    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        ClothingSimulationData copy(failing);
        failing.FailOnAttempt(attempt);
        auto copied = CopyClothingSimulationData(source, copy);
        CHECK(!copied && copied.Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
    }

    // 실패가 없으면 다시 같은 사본이다.
    ClothingSimulationData copy(failing);
    REQUIRE(CopyClothingSimulationData(source, copy));
    CHECK(CopyTestSame(source, copy));
}

} // namespace clothing_data_copy_tests_file
