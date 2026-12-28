#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshLodGroup.h>
#include <TargetProfiles/TargetProfile.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 정적 메시 LOD 그룹 함수의 시험이다(Docs/Design/MeshAnimationAssets 5.8.2절): 찾기, 축소 설정의
// 기본값과 보정, 스트리밍 LOD 수, 그룹 고르기.
using namespace rocks;
namespace static_mesh_lod_group_tests_file {

namespace {

constexpr uint32 NoLimit = NumericLimits<uint32>::Max();
constexpr uint32 SourceTriangles = 1000;
constexpr uint32 SourceVertices = 600;
constexpr int32 AuthoredLightMap = 128;

// 이름 둘을 가진 pool과 메시 하나다.
struct GroupScene {
    explicit GroupScene(Allocator& allocator) noexcept : names(system), mesh(allocator) {
        ready = names.Initialize().IsOk();
        auto one = names.TryIntern("One");
        auto two = names.TryIntern("Two");
        ready = ready && one && two;
        if (ready) {
            first = one.Value();
            second = two.Value();
        }
    }

    // 원본이 있는 LOD를 더한다.
    StaticMeshSourceLod* AddLod() noexcept {
        auto lod = mesh.sourceLods.TryEmplaceBack(mesh.sourceLods.GetAllocator());
        if (!lod) {
            return nullptr;
        }

        lod.Value()->hasSource = true;
        lod.Value()->importedWithBase = true;
        lod.Value()->source.triangleCount = SourceTriangles;
        lod.Value()->source.vertexCount = SourceVertices;
        lod.Value()->source.polygonGroupCount = 2;
        return lod.Value();
    }

    bool AddSection(int32 lod, int32 section) noexcept {
        MeshSectionInfoEntry entry;
        entry.lod = lod;
        entry.section = section;
        entry.info.castShadow = false;
        return mesh.sectionInfo.TryPushBack(entry).IsOk();
    }

    usize SectionCount(int32 lod) const noexcept {
        usize count = 0;
        for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
            count += entry.lod == lod ? 1 : 0;
        }

        return count;
    }

    SystemAllocator system;
    NamePool names;
    StaticMesh mesh;
    Name first;
    Name second;
    bool ready = false;
};

} // namespace

TEST(StaticMeshLodGroup_Find) {
    SystemAllocator allocator;
    GroupScene scene(allocator);
    REQUIRE(scene.ready);
    TargetProfile profile(allocator);
    auto empty = FindStaticMeshLodGroup(profile, scene.names, scene.first);
    REQUIRE(empty);
    CHECK(empty.Value() == nullptr);

    MeshLodGroup group(allocator);
    group.lodCount = 3;
    String key(allocator);
    REQUIRE(key.TryAssign("ONE"));
    REQUIRE(profile.meshLodGroups.InsertOrAssign(Move(key), Move(group)).IsOk());
    auto found = FindStaticMeshLodGroup(profile, scene.names, scene.first);
    REQUIRE(found);
    REQUIRE(found.Value() != nullptr);
    CHECK(found.Value()->lodCount == 3);
    auto unknown = FindStaticMeshLodGroup(profile, scene.names, scene.second);
    auto none = FindStaticMeshLodGroup(profile, scene.names, Name());
    REQUIRE(unknown && none);
    CHECK(unknown.Value() == nullptr && none.Value() == nullptr);
}

TEST(StaticMeshLodGroup_Defaults) {
    SystemAllocator allocator;
    MeshLodGroup group(allocator);
    // 아무것도 정하지 않은 그룹은 축소 설정의 기본값이다.
    CHECK(AreMeshReductionSettingsEqual(MeshLodGroupReduction(group, 0), MeshReductionSettings{}));
    CHECK(AreMeshReductionSettingsEqual(MeshLodGroupReduction(group, 7), MeshReductionSettings{}));

    group.basePercentTriangles = 0.5f;
    group.lodPercentTriangles = 0.5f;
    group.basePercentVertices = 1.0f;
    group.lodPercentVertices = 0.25f;
    group.terminationCriterion = MeshLodGroupTermination::Any;
    group.maxDeviation = 3.0f;
    group.pixelError = 12.0f;
    group.weldingThreshold = 0.5f;
    group.hardAngleThreshold = 60.0f;
    group.silhouetteImportance = MeshLodGroupImportance::High;
    group.textureImportance = MeshLodGroupImportance::Lowest;
    group.shadingImportance = MeshLodGroupImportance::Off;
    // LOD 1의 최대 수가 LOD 0보다 크면 LOD 0의 것이고, 칸이 없는 LOD는 앞 LOD의 것이다.
    REQUIRE(group.maxTriangles.TryPushBack(500) && group.maxTriangles.TryPushBack(900) &&
            group.maxTriangles.TryPushBack(100));
    const MeshReductionSettings base = MeshLodGroupReduction(group, 0);
    const MeshReductionSettings next = MeshLodGroupReduction(group, 1);
    const MeshReductionSettings last = MeshLodGroupReduction(group, 3);
    CHECK(base.percentTriangles == 0.5f && next.percentTriangles == 0.25f &&
          last.percentTriangles == 0.0625f);
    CHECK(base.percentVertices == 1.0f && next.percentVertices == 0.25f);
    CHECK(base.maxTriangles == 500 && next.maxTriangles == 500 && last.maxTriangles == 100);
    CHECK(base.maxVertices == NoLimit && last.maxVertices == NoLimit);
    CHECK(last.terminationCriterion == MeshReductionTermination::Any && last.baseLod == 0);
    CHECK(last.maxDeviation == 3.0f && last.pixelError == 12.0f && last.weldingThreshold == 0.5f &&
          last.hardAngleThreshold == 60.0f);
    CHECK(last.silhouetteImportance == MeshFeatureImportance::High &&
          last.textureImportance == MeshFeatureImportance::Lowest &&
          last.shadingImportance == MeshFeatureImportance::Off);
}

TEST(StaticMeshLodGroup_Adjust) {
    SystemAllocator allocator;
    MeshLodGroup group(allocator);
    MeshReductionSettings settings;
    settings.percentTriangles = 0.5f;
    settings.percentVertices = 0.8f;
    settings.maxTriangles = 300;
    settings.baseLod = 2;
    settings.weldingThreshold = 1.0f;
    // 보정이 없으면 그대로다. 그룹의 기본값은 상관없다.
    group.lodPercentTriangles = 0.1f;
    group.pixelError = 50.0f;
    CHECK(AreMeshReductionSettingsEqual(AdjustMeshReduction(group, settings, 1), settings));

    group.basePercentTrianglesScale = 0.5f;
    group.basePercentVerticesScale = 0.25f;
    group.lodPercentTrianglesScale = 0.1f;
    group.lodPercentVerticesScale = 0.0f;
    group.maxDeviationBias = -1.0f;
    group.pixelErrorBias = 4.0f;
    group.weldingThresholdBias = 0.5f;
    group.hardAngleThresholdBias = 20.0f;
    group.silhouetteImportanceBias = 1;
    group.textureImportanceBias = -5;
    group.shadingImportanceBias = 5;
    const MeshReductionSettings base = AdjustMeshReduction(group, settings, 0);
    const MeshReductionSettings later = AdjustMeshReduction(group, settings, 1);
    CHECK(base.percentTriangles == 0.25f && base.percentVertices == 0.8f * 0.25f);
    CHECK(later.percentTriangles == 0.5f * 0.1f && later.percentVertices == 0.0f);
    CHECK(later.maxTriangles == 300 && later.maxVertices == NoLimit && later.baseLod == 2);
    CHECK(later.maxDeviation == 0.0f && later.pixelError == 12.0f &&
          later.weldingThreshold == 1.5f && later.hardAngleThreshold == 100.0f);
    CHECK(later.silhouetteImportance == MeshFeatureImportance::High &&
          later.textureImportance == MeshFeatureImportance::Off &&
          later.shadingImportance == MeshFeatureImportance::Highest);

    group.pixelErrorBias = -1000.0f;
    group.weldingThresholdBias = -10.0f;
    group.hardAngleThresholdBias = 180.0f;
    const MeshReductionSettings clamped = AdjustMeshReduction(group, settings, 1);
    CHECK(clamped.pixelError == 1.0f && clamped.weldingThreshold == 0.0f &&
          clamped.hardAngleThreshold == 180.0f);
}

TEST(StaticMeshLodGroup_StreamedLods) {
    SystemAllocator allocator;
    MeshLodGroup group(allocator);
    group.streamedLods = 2;
    CHECK(StaticMeshStreamedLodCount(StaticMeshGroupStreamedLods, nullptr, 4) == 0);
    CHECK(StaticMeshStreamedLodCount(StaticMeshGroupStreamedLods, &group, 4) == 0);
    group.supportLodStreaming = true;
    CHECK(StaticMeshStreamedLodCount(StaticMeshGroupStreamedLods, &group, 4) == 2);
    CHECK(StaticMeshStreamedLodCount(StaticMeshGroupStreamedLods, &group, 2) == 1);
    CHECK(StaticMeshStreamedLodCount(1, &group, 4) == 1);
    CHECK(StaticMeshStreamedLodCount(0, &group, 4) == 0);
    CHECK(StaticMeshStreamedLodCount(9, nullptr, 4) == 3);
    CHECK(StaticMeshStreamedLodCount(9, &group, 0) == 0);
}

// 그룹을 고르면 LOD 수, 축소 설정, 라이트맵 해상도를 쓰고, 줄이게 된 뒤 LOD의 원본과 섹션 정보를
// 지운다.
TEST(StaticMeshLodGroup_Set) {
    SystemAllocator allocator;
    GroupScene scene(allocator);
    REQUIRE(scene.ready);
    StaticMesh& mesh = scene.mesh;
    mesh.autoComputeLodScreenSize = false;
    mesh.lightMapCoordinateIndex = 1;
    StaticMeshSourceLod* first = scene.AddLod();
    REQUIRE(first != nullptr);
    first->hasBakedSource = true;
    first->reduction.percentTriangles = 0.9f;
    StaticMeshSourceLod* second = scene.AddLod();
    REQUIRE(second != nullptr);
    REQUIRE(second->importFile.path.TryAssign("Meshes/Lod1.fbx"));
    REQUIRE(scene.AddSection(0, 0) && scene.AddSection(1, 0) && scene.AddSection(5, 0));

    MeshLodGroup group(allocator);
    group.lodCount = 3;
    group.lodPercentTriangles = 0.5f;
    group.lightMapResolution = 61;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.first, &group));
    CHECK(mesh.lodGroup == scene.first && mesh.autoComputeLodScreenSize);
    CHECK(mesh.lightMapResolution == 64);
    REQUIRE(mesh.sourceLods.Size() == 3);
    for (uint32 lod = 0; lod < 3; ++lod) {
        CHECK(AreMeshReductionSettingsEqual(mesh.sourceLods[lod].reduction,
                                            MeshLodGroupReduction(group, lod)));
        CHECK(!mesh.sourceLods[lod].hasBakedSource);
        CHECK(mesh.sourceLods[lod].hasSource == (lod == 0));
    }

    CHECK(mesh.sourceLods[0].source.triangleCount == SourceTriangles &&
          mesh.sourceLods[0].importedWithBase);
    CHECK(mesh.sourceLods[1].source.triangleCount == 0 && !mesh.sourceLods[1].importedWithBase &&
          mesh.sourceLods[1].importFile.path.IsEmpty());
    CHECK(mesh.sourceLods[2].build.dstLightmapIndex == 1);
    CHECK(scene.SectionCount(0) == 1 && mesh.sectionInfo.Size() == 1);

    // LOD 수가 줄면 뒤 LOD와 그 섹션 정보를 지운다.
    REQUIRE(scene.AddSection(1, 0) && scene.AddSection(2, 0));
    group.lodCount = 1;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.second, &group));
    CHECK(mesh.sourceLods.Size() == 1 && mesh.sectionInfo.Size() == 1 &&
          mesh.lodGroup == scene.second);
}

// 줄이지 않는 그룹은 손으로 만든 LOD를 지키고, 같은 그룹을 다시 고르면 섹션 정보를 지킨다. 그룹이
// 없으면 이름만 바뀐다.
TEST(StaticMeshLodGroup_SetKeepsAuthoredData) {
    SystemAllocator allocator;
    GroupScene scene(allocator);
    REQUIRE(scene.ready);
    StaticMesh& mesh = scene.mesh;
    REQUIRE(scene.AddLod() != nullptr && scene.AddLod() != nullptr);
    REQUIRE(scene.AddSection(1, 1));
    MeshLodGroup group(allocator);
    group.lodCount = 2;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.first, &group));
    CHECK(mesh.sourceLods[1].hasSource && mesh.sourceLods[1].importedWithBase);
    CHECK(scene.SectionCount(1) == 1);

    // 같은 이름으로 줄이게 되면 원본은 지우지만, 고친 섹션 값은 모두 적어 지킨다.
    group.lodPercentTriangles = 0.5f;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.first, &group));
    CHECK(!mesh.sourceLods[1].hasSource);
    CHECK(scene.SectionCount(1) == 2);
    bool kept = false;
    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        kept = kept || (entry.lod == 1 && entry.section == 1 && !entry.info.castShadow);
    }

    CHECK(kept);

    mesh.lightMapResolution = AuthoredLightMap;
    const MeshReductionSettings before = mesh.sourceLods[1].reduction;
    REQUIRE(SetStaticMeshLodGroup(mesh, Name(), nullptr));
    CHECK(mesh.lodGroup.IsNone() && mesh.sourceLods.Size() == 2 &&
          mesh.lightMapResolution == AuthoredLightMap);
    CHECK(AreMeshReductionSettingsEqual(mesh.sourceLods[1].reduction, before));

    // LOD가 없는 메시에는 줄일 원본이 없다.
    GroupScene empty(allocator);
    REQUIRE(empty.ready);
    REQUIRE(SetStaticMeshLodGroup(empty.mesh, empty.first, &group));
    CHECK(empty.mesh.sourceLods.IsEmpty() && empty.mesh.lodGroup == empty.first);
}

// 줄이지 않는 그룹으로 바꾸면 앞 LOD의 사본인 LOD(제 원본이 없음)도 섹션 정보를 지킨다. 줄이는
// 그룹으로 바꾸면 지운다.
TEST(StaticMeshLodGroup_SetKeepsCopySections) {
    SystemAllocator allocator;
    GroupScene scene(allocator);
    REQUIRE(scene.ready && scene.AddLod() != nullptr);
    StaticMesh& mesh = scene.mesh;
    REQUIRE(mesh.sourceLods.TryEmplaceBack(allocator).IsOk());
    REQUIRE(scene.AddSection(1, 0) && scene.AddSection(1, 1));
    MeshLodGroup group(allocator);
    group.lodCount = 2;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.first, &group));
    CHECK(!mesh.sourceLods[1].hasSource && scene.SectionCount(1) == 2);

    group.lodPercentTriangles = 0.5f;
    REQUIRE(SetStaticMeshLodGroup(mesh, scene.second, &group));
    CHECK(scene.SectionCount(1) == 0);
}

// 할당에 실패하면 메시가 그대로다.
TEST(StaticMeshLodGroup_SetAllocationFailure) {
    SystemAllocator system;
    MeshLodGroup group(system);
    group.lodCount = 8;
    group.lodPercentTriangles = 0.5f;
    constexpr uint64 MaxAttempts = 16;
    bool completed = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !completed; ++attempt) {
        test::NFailAllocator allocator(system);
        GroupScene scene(allocator);
        REQUIRE(scene.ready && scene.AddLod() != nullptr && scene.AddLod() != nullptr);
        REQUIRE(scene.AddSection(1, 1));
        allocator.FailOnAttempt(attempt);
        completed = static_cast<bool>(SetStaticMeshLodGroup(scene.mesh, scene.first, &group));
        allocator.DisableFailure();
        if (!completed) {
            CHECK(scene.mesh.lodGroup.IsNone() && scene.mesh.sourceLods.Size() == 2);
            CHECK(scene.mesh.sourceLods[1].hasSource && scene.SectionCount(1) == 1);
        }
    }

    CHECK(completed);
}

} // namespace static_mesh_lod_group_tests_file
