#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshCook.h>
#include <TestSupport/Test.h>

// 메시 LOD 설정 편집 시험이다(Docs/Design/MeshEditor 9.11절).
using namespace rocks;
namespace mesh_lod_editing_tests_file {

// 기본 화면 크기가 sizes인 LOD를 만든다.
bool AddLods(StaticMesh& mesh, Span<const float> sizes) noexcept {
    for (const float size : sizes) {
        auto lod = mesh.sourceLods.TryEmplaceBack(mesh.sourceLods.GetAllocator());
        if (!lod) {
            return false;
        }

        lod.Value()->hasSource = true;
        lod.Value()->screenSize.defaultValue = size;
    }

    return true;
}

float SizeOf(const StaticMesh& mesh, usize lod) noexcept {
    return mesh.sourceLods[lod].screenSize.defaultValue;
}

// 필드 하나씩 바꾼 설정은 모두 다르고, 되돌리면 같다.
TEST(MeshLodEditing_BuildSettingsEqual) {
    CHECK(AreMeshBuildSettingsEqual(MeshBuildSettings{}, MeshBuildSettings{}));
    MeshBuildSettings changed[MeshBuildSettingFieldCount];
    changed[0].recomputeNormals = false;
    changed[1].recomputeTangents = false;
    changed[2].useMikkTSpace = false;
    changed[3].computeWeightedNormals = true;
    changed[4].removeDegenerates = false;
    changed[5].buildReversedIndexBuffer = false;
    changed[6].useHighPrecisionTangentBasis = true;
    changed[7].useFullPrecisionUVs = true;
    changed[8].generateLightmapUVs = false;
    changed[9].minLightmapResolution = 65;
    changed[10].srcLightmapIndex = 1;
    changed[11].dstLightmapIndex = 2;
    changed[12].buildScale.z = -1.0;
    changed[13].generateDistanceFieldAsIfTwoSided = true;
    changed[14].distanceFieldResolutionScale = 2.0f;
    changed[15].maxLumenMeshCards = 13;
    changed[16].supportFaceRemap = true;
    for (uint32 index = 0; index < MeshBuildSettingFieldCount; ++index) {
        CHECK(!AreMeshBuildSettingsEqual(changed[index], MeshBuildSettings{}));
        CHECK(!AreMeshBuildSettingsEqual(MeshBuildSettings{}, changed[index]));
        CHECK(AreMeshBuildSettingsEqual(changed[index], changed[index]));
        CHECK(IsMeshBuildSettingChanged(changed[index], static_cast<MeshBuildSettingField>(index)));
    }
}

// 고른 LOD만 바뀌고 다른 필드는 그대로다.
TEST(MeshLodEditing_ApplyWritesOnlyTheGivenLods) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.autoComputeLodScreenSize = false;
    mesh.sourceLods[1].reduction.percentTriangles = 0.5f;
    StaticMeshLodBuildChange changes[2];
    changes[0].lod = 2;
    changes[0].build.recomputeNormals = false;
    changes[1].lod = 0;
    changes[1].build.maxLumenMeshCards = 4;
    auto applied = ApplyStaticMeshLodSettings(mesh, changes);
    REQUIRE(applied);
    CHECK(applied.Value());
    CHECK(!mesh.sourceLods[2].build.recomputeNormals);
    CHECK(mesh.sourceLods[0].build.maxLumenMeshCards == 4);
    CHECK(AreMeshBuildSettingsEqual(mesh.sourceLods[1].build, MeshBuildSettings{}));
    CHECK(mesh.sourceLods[1].reduction.percentTriangles == 0.5f);
    CHECK(SizeOf(mesh, 0) == 1.0f && SizeOf(mesh, 1) == 0.5f && SizeOf(mesh, 2) == 0.25f);

    // 같은 값을 다시 쓰면 바뀐 것이 없다.
    auto again = ApplyStaticMeshLodSettings(mesh, changes);
    REQUIRE(again);
    CHECK(!again.Value());
}

// 없는 LOD가 섞이면 앞의 것도 쓰지 않는다.
TEST(MeshLodEditing_ApplyRejectsAMissingLod) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.autoComputeLodScreenSize = false;
    StaticMeshLodBuildChange changes[2];
    changes[0].build.recomputeNormals = false;
    changes[1].lod = 2;
    auto applied = ApplyStaticMeshLodSettings(mesh, changes);
    CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.sourceLods[0].build.recomputeNormals);
    CHECK(SizeOf(mesh, 0) == 0.0f);
}

// 화면 크기 맞춤: LOD 0은 1.0, 앞보다 작지 않은 LOD는 1 - 0.01 x 번호(맞춘 앞 값과 비교),
// 플랫폼별 값은 그대로다.
TEST(MeshLodEditing_ApplySeparatesScreenSizes) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.3f, 1.0f, 0.5f, 0.5f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.autoComputeLodScreenSize = false;
    const Name platform{};
    REQUIRE(mesh.sourceLods[1].screenSize.perPlatform.Insert(platform, 0.9f));
    auto applied = ApplyStaticMeshLodSettings(mesh, {});
    REQUIRE(applied);
    CHECK(applied.Value());
    CHECK(SizeOf(mesh, 0) == 1.0f);
    CHECK(SizeOf(mesh, 1) == 1.0f - 0.01f);
    CHECK(SizeOf(mesh, 2) == 0.5f);
    CHECK(SizeOf(mesh, 3) == 1.0f - 0.01f * 3.0f);
    const float* kept = mesh.sourceLods[1].screenSize.perPlatform.Find(platform);
    CHECK(kept != nullptr && *kept == 0.9f);
}

// 화면 크기가 자동이면 빌드 설정만 쓴다.
TEST(MeshLodEditing_ApplyKeepsAutoScreenSizes) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    StaticMeshLodBuildChange change;
    change.lod = 1;
    change.build.computeWeightedNormals = true;
    auto applied =
        ApplyStaticMeshLodSettings(mesh, Span<const StaticMeshLodBuildChange>(&change, 1));
    REQUIRE(applied);
    CHECK(applied.Value());
    CHECK(mesh.sourceLods[1].build.computeWeightedNormals);
    CHECK(SizeOf(mesh, 0) == 0.0f && SizeOf(mesh, 1) == 0.0f);
}

// 빌드가 받는 축 값: 0이 아니고 float로 옮긴 값과 역수가 유한하다(음수도 된다).
TEST(MeshLodEditing_BuildScaleAxis) {
    CHECK(IsMeshBuildScaleAxisValid(1.0));
    CHECK(IsMeshBuildScaleAxisValid(-2.5));
    CHECK(!IsMeshBuildScaleAxisValid(0.0));
    CHECK(!IsMeshBuildScaleAxisValid(1e39));
    CHECK(!IsMeshBuildScaleAxisValid(-1e39));
    CHECK(!IsMeshBuildScaleAxisValid(1e-60));
    CHECK(!IsMeshBuildScaleAxisValid(1e-40));
    const double infinity = NumericLimits<double>::Max() * 2.0;
    CHECK(!IsMeshBuildScaleAxisValid(infinity));
    CHECK(!IsMeshBuildScaleAxisValid(infinity - infinity));
}

// LOD가 없는 메시도 받는다.
TEST(MeshLodEditing_ApplyAcceptsAnEmptyMesh) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    auto applied = ApplyStaticMeshLodSettings(mesh, {});
    CHECK(applied && !applied.Value());
    CHECK(SetStaticMeshAutoScreenSize(mesh, false));
}

// 자동 계산 끄기는 자동 값을 옮기고, 켜기는 플래그만 바꾼다.
TEST(MeshLodEditing_AutoScreenSize) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    REQUIRE(mesh.autoComputeLodScreenSize);
    CHECK(!SetStaticMeshAutoScreenSize(mesh, true));
    CHECK(SizeOf(mesh, 1) == 0.0f);
    CHECK(SetStaticMeshAutoScreenSize(mesh, false));
    CHECK(!mesh.autoComputeLodScreenSize);
    float expected[3] = {};
    StaticMeshAutoScreenSizes(expected);
    CHECK(SizeOf(mesh, 0) == 1.0f);
    CHECK(SizeOf(mesh, 1) == expected[1] && SizeOf(mesh, 2) == expected[2]);

    // 손으로 정한 값은 다시 꺼진 상태를 써도 덮지 않고, 켜도 남는다.
    mesh.sourceLods[2].screenSize.defaultValue = 0.125f;
    CHECK(!SetStaticMeshAutoScreenSize(mesh, false));
    CHECK(SetStaticMeshAutoScreenSize(mesh, true));
    CHECK(SizeOf(mesh, 2) == 0.125f);
}

// 섹션 정보 (lod, section)을 더한다. materialIndex로 어느 항목인지 알아본다.
bool AddInfo(StaticMesh& mesh, int32 lod, int32 section, int32 mark) noexcept {
    MeshSectionInfoEntry entry;
    entry.lod = lod;
    entry.section = section;
    entry.info.materialIndex = mark;
    return mesh.sectionInfo.TryPushBack(entry).IsOk();
}

bool IsInfo(const StaticMesh& mesh, usize index, int32 lod, int32 section, int32 mark) noexcept {
    const MeshSectionInfoEntry& entry = mesh.sectionInfo[index];
    return entry.lod == lod && entry.section == section && entry.info.materialIndex == mark;
}

// 가운데 LOD를 지우면 뒤 LOD와 그 섹션 정보가 하나씩 당겨지고, 다른 필드는 그대로다.
TEST(MeshLodEditing_RemoveLodShiftsTheRest) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f, 0.125f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.minLod.defaultValue = 3;
    mesh.lodForCollision = 3;
    REQUIRE(AddInfo(mesh, 0, 0, 1) && AddInfo(mesh, 0, 1, 2) && AddInfo(mesh, 1, 0, 3) &&
            AddInfo(mesh, 1, 2, 4) && AddInfo(mesh, 2, 1, 5) && AddInfo(mesh, 3, 0, 6));
    REQUIRE(RemoveStaticMeshLod(mesh, 1));
    REQUIRE(mesh.sourceLods.Size() == 3u);
    CHECK(SizeOf(mesh, 0) == 1.0f && SizeOf(mesh, 1) == 0.25f && SizeOf(mesh, 2) == 0.125f);
    REQUIRE(mesh.sectionInfo.Size() == 4u);
    CHECK(IsInfo(mesh, 0, 0, 0, 1) && IsInfo(mesh, 1, 0, 1, 2));
    CHECK(IsInfo(mesh, 2, 1, 1, 5) && IsInfo(mesh, 3, 2, 0, 6));
    CHECK(mesh.minLod.defaultValue == 3);
    CHECK(mesh.lodForCollision == 3);

    // 끝 LOD는 그 항목만 없어진다.
    REQUIRE(RemoveStaticMeshLod(mesh, 2));
    REQUIRE(mesh.sourceLods.Size() == 2u && mesh.sectionInfo.Size() == 3u);
    CHECK(IsInfo(mesh, 2, 1, 1, 5));
}

// LOD 0과 없는 LOD는 지우지 못한다.
TEST(MeshLodEditing_RemoveLodRejects) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    auto empty = RemoveStaticMeshLod(mesh, 0);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    const float sizes[] = {1.0f, 0.5f};
    REQUIRE(AddLods(mesh, sizes));
    REQUIRE(AddInfo(mesh, 1, 0, 1));
    const uint32 missing[] = {0, 2, NumericLimits<uint32>::Max()};
    for (const uint32 lod : missing) {
        auto removed = RemoveStaticMeshLod(mesh, lod);
        CHECK(!removed && removed.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(mesh.sourceLods.Size() == 2u && mesh.sectionInfo.Size() == 1u);
}

// 축소 기준: 지운 LOD보다 뒤면 당기고 앞이면 그대로다. 지운 LOD였으면 바로 앞의 직접 만든 LOD다.
TEST(MeshLodEditing_RemoveLodMovesReductionBase) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f, 0.125f, 0.0625f, 0.03125f};
    REQUIRE(AddLods(mesh, sizes));
    for (usize lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        mesh.sourceLods[lod].reduction.percentTriangles = 1.0f;
    }

    // 3은 생성 LOD(원본 없음)라 기준이 되지 못한다. 5는 자기 원본을 줄인다.
    mesh.sourceLods[3].hasSource = false;
    mesh.sourceLods[1].reduction.baseLod = 0;
    mesh.sourceLods[3].reduction.baseLod = 2;
    mesh.sourceLods[4].reduction.baseLod = 2;
    mesh.sourceLods[5].reduction.baseLod = 5;
    REQUIRE(RemoveStaticMeshLod(mesh, 2));
    CHECK(mesh.sourceLods[1].reduction.baseLod == 0);
    CHECK(mesh.sourceLods[2].reduction.baseLod == 1);
    CHECK(mesh.sourceLods[3].reduction.baseLod == 1);
    CHECK(mesh.sourceLods[4].reduction.baseLod == 4);
    CHECK(mesh.sourceLods[2].reduction.percentTriangles == 1.0f);

    // 앞에 직접 만든 LOD가 없으면 LOD 0이다.
    mesh.sourceLods[2].reduction.baseLod = 1;
    REQUIRE(RemoveStaticMeshLod(mesh, 1));
    CHECK(mesh.sourceLods[1].reduction.baseLod == 0);
}

// 다른 LOD를 줄이는 LOD는 원본이 있어도 직접 만든 LOD가 아니고, 자기 원본을 줄이면 직접 만든 LOD다.
TEST(MeshLodEditing_RemoveLodSkipsReducedBase) {
    const bool reduced[] = {false, true};
    for (const bool inlineReduced : reduced) {
        SystemAllocator allocator;
        StaticMesh mesh(allocator);
        const float sizes[] = {1.0f, 0.5f, 0.25f, 0.125f};
        REQUIRE(AddLods(mesh, sizes));
        mesh.sourceLods[1].source.triangleCount = 100;
        mesh.sourceLods[1].reduction.percentTriangles = 0.5f;
        mesh.sourceLods[1].reduction.baseLod = inlineReduced ? 1 : 0;
        REQUIRE(IsStaticMeshLodGenerated(mesh.sourceLods[1]));
        mesh.sourceLods[3].reduction.baseLod = 2;
        REQUIRE(RemoveStaticMeshLod(mesh, 2));
        CHECK(mesh.sourceLods[2].reduction.baseLod == (inlineReduced ? 1 : 0));
    }
}

// 범위 밖 기준은 0 이상, 그 LOD 번호 이하로 자른다. 지운 LOD 앞은 건드리지 않는다.
TEST(MeshLodEditing_RemoveLodClampsReductionBase) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f, 0.125f, 0.0625f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.sourceLods[1].reduction.baseLod = 9;
    mesh.sourceLods[3].reduction.baseLod = 9;
    mesh.sourceLods[4].reduction.baseLod = -3;
    REQUIRE(RemoveStaticMeshLod(mesh, 2));
    CHECK(mesh.sourceLods[1].reduction.baseLod == 9);
    CHECK(mesh.sourceLods[2].reduction.baseLod == 2);
    CHECK(mesh.sourceLods[3].reduction.baseLod == 0);
}

// 축소기가 생길 때까지 거짓이다(생기면 MX2c4가 이 시험과 함께 바꾼다).
TEST(MeshLodEditing_ReductionIsNotAvailable) {
    CHECK(!IsMeshReductionAvailable());
}

} // namespace mesh_lod_editing_tests_file
