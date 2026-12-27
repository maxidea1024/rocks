#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshTools/MeshLodEditing.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshCook.h>
#include <TestSupport/NFailAllocator.h>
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

// 기본 빌드 설정에서 edit가 고친 것이다.
template <class Edit>
MeshBuildSettings BuildWith(Edit edit) noexcept {
    MeshBuildSettings build;
    edit(build);
    return build;
}

// 기본 축소 설정에서 edit가 고친 것이다.
template <class Edit>
MeshReductionSettings ReductionWith(Edit edit) noexcept {
    MeshReductionSettings reduction;
    edit(reduction);
    return reduction;
}

// changes만 적용한다.
Result<bool> ApplyChanges(StaticMesh& mesh, Span<const StaticMeshLodChange> changes) noexcept {
    return ApplyStaticMeshLodSettings(mesh, {.lodCount = {}, .changes = changes});
}

// LOD 수만 적용한다.
Result<bool> ApplyCount(StaticMesh& mesh, uint32 count) noexcept {
    return ApplyStaticMeshLodSettings(mesh, {.lodCount = count, .changes = {}});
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
    changed[15].maxRadiaMeshCards = 13;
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
    const StaticMeshLodChange changes[] = {
        {.lod = 2,
         .build = BuildWith([](MeshBuildSettings& b) { b.recomputeNormals = false; }),
         .reduction = {}},
        {.lod = 0,
         .build = BuildWith([](MeshBuildSettings& b) { b.maxRadiaMeshCards = 4; }),
         .reduction = {}}};
    auto applied = ApplyChanges(mesh, changes);
    REQUIRE(applied);
    CHECK(applied.Value());
    CHECK(!mesh.sourceLods[2].build.recomputeNormals);
    CHECK(mesh.sourceLods[0].build.maxRadiaMeshCards == 4);
    CHECK(AreMeshBuildSettingsEqual(mesh.sourceLods[1].build, MeshBuildSettings{}));
    CHECK(mesh.sourceLods[1].reduction.percentTriangles == 0.5f);
    CHECK(SizeOf(mesh, 0) == 1.0f && SizeOf(mesh, 1) == 0.5f && SizeOf(mesh, 2) == 0.25f);

    // 같은 값을 다시 쓰면 바뀐 것이 없다.
    auto again = ApplyChanges(mesh, changes);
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
    const StaticMeshLodChange changes[] = {
        {.lod = 0,
         .build = BuildWith([](MeshBuildSettings& b) { b.recomputeNormals = false; }),
         .reduction = {}},
        {.lod = 2, .build = MeshBuildSettings{}, .reduction = {}}};
    auto applied = ApplyStaticMeshLodSettings(mesh, {.lodCount = 3, .changes = changes});
    CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.sourceLods.Size() == 2u && mesh.sourceLods[0].build.recomputeNormals);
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
    auto applied = ApplyStaticMeshLodSettings(mesh, StaticMeshLodSettingsEdit{});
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
    const StaticMeshLodChange changes[] = {
        {.lod = 1,
         .build = BuildWith([](MeshBuildSettings& b) { b.computeWeightedNormals = true; }),
         .reduction = {}}};
    auto applied = ApplyChanges(mesh, changes);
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
    auto applied = ApplyStaticMeshLodSettings(mesh, StaticMeshLodSettingsEdit{});
    CHECK(applied && !applied.Value());
    auto disabled = SetStaticMeshAutoScreenSize(mesh, false, {});
    CHECK(disabled && disabled.Value());

    // 줄일 원본이 없어 LOD 수를 정하지 못한다.
    auto grown = ApplyCount(mesh, 1);
    CHECK(!grown && grown.Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.sourceLods.IsEmpty());
}

// 화면 크기 자동 계산을 바꾼 결과가 expected인지다.
bool AutoChanges(StaticMesh& mesh, bool automatic, bool expected,
                 Span<const float> built = {}) noexcept {
    auto changed = SetStaticMeshAutoScreenSize(mesh, automatic, built);
    return changed && changed.Value() == expected;
}

// 자동 계산 끄기는 자동 값을 옮기고, 켜기는 플래그만 바꾼다.
TEST(MeshLodEditing_AutoScreenSize) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    REQUIRE(mesh.autoComputeLodScreenSize);
    CHECK(AutoChanges(mesh, true, false));
    CHECK(SizeOf(mesh, 1) == 0.0f);
    CHECK(AutoChanges(mesh, false, true));
    CHECK(!mesh.autoComputeLodScreenSize);
    float expected[3] = {};
    StaticMeshAutoScreenSizes(expected);
    CHECK(SizeOf(mesh, 0) == 1.0f);
    CHECK(SizeOf(mesh, 1) == expected[1] && SizeOf(mesh, 2) == expected[2]);

    // 손으로 정한 값은 다시 꺼진 상태를 써도 덮지 않고, 켜도 남는다.
    mesh.sourceLods[2].screenSize.defaultValue = 0.125f;
    CHECK(AutoChanges(mesh, false, false));
    CHECK(AutoChanges(mesh, true, true));
    CHECK(SizeOf(mesh, 2) == 0.125f);
}

// 쿠킹 결과가 있으면 그 화면 크기를 옮긴다. 줄인 LOD가 있는데 결과가 없거나 LOD 수가 다르면 쓰지
// 않는다. baked 원본을 쓰는 LOD는 줄인 LOD가 아니다.
TEST(MeshLodEditing_AutoScreenSizeUsesTheBuiltSizes) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.sourceLods[2].hasSource = false;
    mesh.sourceLods[2].hasBakedSource = false;
    const float built[] = {2.0f, 0.75f, 0.125f};
    const Span<const float> all(built);
    const Span<const float> missing[] = {{}, Span<const float>(built, 2)};
    for (const Span<const float> values : missing) {
        auto refused = SetStaticMeshAutoScreenSize(mesh, false, values);
        CHECK(!refused && refused.Error() == ErrorCode::NotReady);
        CHECK(mesh.autoComputeLodScreenSize && SizeOf(mesh, 0) == 0.0f);
    }

    CHECK(AutoChanges(mesh, false, true, all));
    CHECK(SizeOf(mesh, 0) == 1.0f && SizeOf(mesh, 1) == 0.75f && SizeOf(mesh, 2) == 0.125f);

    CHECK(AutoChanges(mesh, true, true));
    mesh.sourceLods[2].hasBakedSource = true;
    CHECK(AutoChanges(mesh, false, true));
    float expected[3] = {};
    StaticMeshAutoScreenSizes(expected);
    CHECK(SizeOf(mesh, 2) == expected[2]);
}

// 축소 설정만 쓰면 빌드 설정은 그대로고, 둘을 함께 쓸 수 있다. 같은 값은 바뀐 것이 아니다.
TEST(MeshLodEditing_ApplyWritesReduction) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.sourceLods[1].build.computeWeightedNormals = true;
    const StaticMeshLodChange reduce[] = {
        {.lod = 1, .build = {}, .reduction = ReductionWith([](MeshReductionSettings& r) {
                                    r.percentTriangles = 0.25f;
                                })}};
    auto applied = ApplyChanges(mesh, reduce);
    CHECK(applied && applied.Value());
    CHECK(mesh.sourceLods[1].reduction.percentTriangles == 0.25f);
    CHECK(mesh.sourceLods[1].build.computeWeightedNormals);
    applied = ApplyChanges(mesh, reduce);
    CHECK(applied && !applied.Value());

    const StaticMeshLodChange both[] = {
        {.lod = 1,
         .build = MeshBuildSettings{},
         .reduction = ReductionWith([](MeshReductionSettings& r) { r.maxTriangles = 12; })}};
    applied = ApplyChanges(mesh, both);
    CHECK(applied && applied.Value());
    CHECK(!mesh.sourceLods[1].build.computeWeightedNormals);
    CHECK(mesh.sourceLods[1].reduction.percentTriangles == 1.0f);
    CHECK(mesh.sourceLods[1].reduction.maxTriangles == 12);
}

// 쿠킹이 먼저 쓰는 baked 원본은 결과를 바꾸는 축소 설정이 바뀔 때만 지운다.
TEST(MeshLodEditing_ApplyDropsBakedSource) {
    using Edit = void (*)(MeshReductionSettings&);
    struct Case {
        Edit edit;
        bool dropped;
    };
    const Case cases[] = {
        {[](MeshReductionSettings& r) { r.terminationCriterion = MeshReductionTermination::Any; },
         true},
        {[](MeshReductionSettings& r) { r.percentTriangles = 0.5f; }, true},
        {[](MeshReductionSettings& r) { r.maxTriangles = 9; }, true},
        {[](MeshReductionSettings& r) { r.percentVertices = 0.5f; }, true},
        {[](MeshReductionSettings& r) { r.maxVertices = 9; }, true},
        {[](MeshReductionSettings& r) { r.weldingThreshold = 0.5f; }, true},
        {[](MeshReductionSettings& r) { r.baseLod = 1; }, true},
        {[](MeshReductionSettings& r) { r.pixelError = 1.0f; }, false},
        {[](MeshReductionSettings& r) { r.keepSymmetry = true; }, false},
        {[](MeshReductionSettings&) {}, false}};
    for (const Case& test : cases) {
        SystemAllocator allocator;
        StaticMesh mesh(allocator);
        const float sizes[] = {1.0f, 0.5f, 0.25f};
        REQUIRE(AddLods(mesh, sizes));
        mesh.sourceLods[2].hasSource = false;
        mesh.sourceLods[2].hasBakedSource = true;
        mesh.sourceLods[2].bakedSource.triangleCount = 7;
        MeshReductionSettings edited;
        test.edit(edited);
        const StaticMeshLodChange changes[] = {{.lod = 2, .build = {}, .reduction = edited}};
        REQUIRE(ApplyChanges(mesh, changes));
        CHECK(mesh.sourceLods[2].hasBakedSource == !test.dropped);
        CHECK(mesh.sourceLods[2].bakedSource.triangleCount == (test.dropped ? 0u : 7u));
        CHECK(AreMeshReductionSettingsEqual(mesh.sourceLods[2].reduction, edited));
    }
}

// baked 원본을 지울 LOD에 섹션 정보가 일부만 있으면 모두 적어 고쳤던 값이 남는다. 자기 정보가
// 없으면 기준 LOD를 이어받는다.
TEST(MeshLodEditing_DroppedBakedSourceKeepsSections) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f};
    REQUIRE(AddLods(mesh, sizes));
    // 표가 반드시 새 자리를 잡을 만큼이다.
    constexpr uint32 Groups = 64;
    mesh.sourceLods[0].source.polygonGroupCount = Groups;
    for (uint32 lod = 1; lod < 3; ++lod) {
        mesh.sourceLods[lod].hasSource = false;
        mesh.sourceLods[lod].hasBakedSource = true;
        mesh.sourceLods[lod].bakedSource.polygonGroupCount = Groups;
    }

    MeshSectionInfoEntry base;
    base.info.materialIndex = 3;
    MeshSectionInfoEntry own;
    own.lod = 1;
    own.section = 1;
    own.info.materialIndex = 7;
    REQUIRE(mesh.sectionInfo.TryPushBack(base) && mesh.sectionInfo.TryPushBack(own));
    MeshReductionSettings edited;
    edited.percentTriangles = 0.5f;
    const StaticMeshLodChange changes[] = {{.lod = 1, .build = {}, .reduction = edited},
                                           {.lod = 2, .build = {}, .reduction = edited}};
    allocator.FailFromAttempt(1);
    auto failed = ApplyChanges(mesh, changes);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    CHECK(mesh.sectionInfo.Size() == 2u && mesh.sourceLods[1].hasBakedSource &&
          mesh.sourceLods[1].reduction.percentTriangles == 1.0f);

    allocator.DisableFailure();
    REQUIRE(ApplyChanges(mesh, changes));
    CHECK(!mesh.sourceLods[1].hasBakedSource && !mesh.sourceLods[2].hasBakedSource);
    CHECK(mesh.sectionInfo.Size() == Groups + 1u);
    CHECK(StaticMeshSectionLod(mesh, 1) == 1u && StaticMeshSectionLod(mesh, 2) == 0u);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 1, 0).materialIndex == 3);
    CHECK(StaticMeshSectionInfoForEdit(mesh, 1, 1).materialIndex == 7);
}

// LOD를 늘리면 원본 없는 LOD가 생기고, 바로 앞의 직접 만든 LOD를 절반씩 줄인다.
TEST(MeshLodEditing_GrowAddsReducedLods) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.lightMapCoordinateIndex = 3;
    // LOD 2는 LOD 0을 줄이므로 기준이 되지 못한다.
    mesh.sourceLods[2].hasSource = false;
    MeshSectionInfoEntry stale;
    stale.lod = 3;
    REQUIRE(mesh.sectionInfo.TryPushBack(stale));
    auto grown = ApplyCount(mesh, 5);
    REQUIRE(grown && grown.Value());
    REQUIRE(mesh.sourceLods.Size() == 5u);
    for (usize lod = 3; lod < 5; ++lod) {
        const StaticMeshSourceLod& made = mesh.sourceLods[lod];
        CHECK(!made.hasSource && !made.hasBakedSource);
        CHECK(made.reduction.baseLod == 1);
        CHECK(made.reduction.percentTriangles == (lod == 3 ? 0.25f : 0.125f));
        CHECK(made.build.dstLightmapIndex == 3);
        CHECK(SizeOf(mesh, lod) == 0.0f);
    }

    CHECK(mesh.sectionInfo.IsEmpty());
    grown = ApplyCount(mesh, 5);
    CHECK(grown && !grown.Value());
}

// 기준은 이번에 고친 설정으로 정한다: LOD 1이 LOD 0을 줄이게 되면 새 LOD의 기준은 0이다.
TEST(MeshLodEditing_GrowSeesTheNewSettings) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {0.0f, 0.0f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.sourceLods[1].source.triangleCount = 100;
    const StaticMeshLodChange changes[] = {
        {.lod = 1, .build = {}, .reduction = ReductionWith([](MeshReductionSettings& r) {
                                    r.percentTriangles = 0.5f;
                                })}};
    REQUIRE(ApplyStaticMeshLodSettings(mesh, {.lodCount = 3, .changes = changes}));
    CHECK(mesh.sourceLods[2].reduction.baseLod == 0);
    CHECK(mesh.sourceLods[2].reduction.percentTriangles == 0.25f);
}

// 화면 크기를 손으로 정하는 메시에 늘린 LOD는 자동 값이다. 앞 LOD보다 작지 않으면 절반이다.
TEST(MeshLodEditing_GrowSetsManualScreenSizes) {
    float automatic[4] = {};
    StaticMeshAutoScreenSizes(automatic);
    const float second[] = {0.9f, 0.1f};
    for (const float size : second) {
        SystemAllocator allocator;
        StaticMesh mesh(allocator);
        const float sizes[] = {1.0f, size};
        REQUIRE(AddLods(mesh, sizes));
        mesh.autoComputeLodScreenSize = false;
        REQUIRE(ApplyCount(mesh, 4));
        CHECK(SizeOf(mesh, 1) == size);
        CHECK(SizeOf(mesh, 2) == (size > 0.5f ? automatic[2] : size * 0.5f));
        CHECK(SizeOf(mesh, 3) == (size > 0.5f ? automatic[3] : size * 0.25f));
    }
}

// LOD를 줄이면 뒤 LOD와 그 섹션 정보가 없어진다. 지울 LOD의 변경은 함께 없어진다.
TEST(MeshLodEditing_ShrinkRemovesTheLastLods) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f};
    REQUIRE(AddLods(mesh, sizes));
    for (int32 lod = 0; lod < 3; ++lod) {
        MeshSectionInfoEntry entry;
        entry.lod = lod;
        REQUIRE(mesh.sectionInfo.TryPushBack(entry));
    }

    const StaticMeshLodChange changes[] = {
        {.lod = 2,
         .build = BuildWith([](MeshBuildSettings& b) { b.recomputeNormals = false; }),
         .reduction = {}}};
    auto applied = ApplyStaticMeshLodSettings(mesh, {.lodCount = 2, .changes = changes});
    CHECK(applied && applied.Value());
    CHECK(mesh.sourceLods.Size() == 2u);
    REQUIRE(mesh.sectionInfo.Size() == 2u);
    CHECK(mesh.sectionInfo[1].lod == 1);
    CHECK(mesh.sourceLods[1].build.recomputeNormals);
}

// 범위 밖 LOD 수는 아무것도 쓰지 않는다.
TEST(MeshLodEditing_ApplyRejectsTheCount) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f};
    REQUIRE(AddLods(mesh, sizes));
    const StaticMeshLodChange changes[] = {
        {.lod = 0,
         .build = BuildWith([](MeshBuildSettings& b) { b.recomputeNormals = false; }),
         .reduction = {}}};
    const uint32 counts[] = {0, StaticMeshMaxLods + 1, NumericLimits<uint32>::Max()};
    for (const uint32 count : counts) {
        auto applied = ApplyStaticMeshLodSettings(mesh, {.lodCount = count, .changes = changes});
        CHECK(!applied && applied.Error() == ErrorCode::InvalidArgument);
        CHECK(mesh.sourceLods.Size() == 2u && mesh.sourceLods[0].build.recomputeNormals);
    }

    CHECK(ApplyCount(mesh, StaticMeshMaxLods));
    CHECK(mesh.sourceLods.Size() == StaticMeshMaxLods);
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

// 지운 LOD를 줄이던 LOD는 결과의 수가 남도록 비율이 바뀐다. 다른 LOD를 줄이던 LOD는 그대로다.
TEST(MeshLodEditing_RemoveLodKeepsTheReducedSize) {
    SystemAllocator allocator;
    StaticMesh mesh(allocator);
    const float sizes[] = {1.0f, 0.5f, 0.25f, 0.125f};
    REQUIRE(AddLods(mesh, sizes));
    mesh.sourceLods[0].source.triangleCount = 1000;
    mesh.sourceLods[0].source.vertexCount = 800;
    // LOD 1은 LOD 0의 절반(500개, 400개)이다.
    mesh.sourceLods[1].hasSource = false;
    mesh.sourceLods[1].reduction.percentTriangles = 0.5f;
    mesh.sourceLods[2].hasSource = false;
    mesh.sourceLods[2].reduction.baseLod = 1;
    mesh.sourceLods[2].reduction.terminationCriterion = MeshReductionTermination::Any;
    mesh.sourceLods[2].reduction.percentTriangles = 0.5f;
    mesh.sourceLods[2].reduction.percentVertices = 0.25f;
    mesh.sourceLods[3].hasSource = false;
    mesh.sourceLods[3].reduction.percentTriangles = 0.125f;
    REQUIRE(RemoveStaticMeshLod(mesh, 1));
    CHECK(mesh.sourceLods[1].reduction.baseLod == 0);
    CHECK(mesh.sourceLods[1].reduction.percentTriangles == 0.25f);
    CHECK(mesh.sourceLods[1].reduction.percentVertices == 0.125f);
    CHECK(mesh.sourceLods[2].reduction.percentTriangles == 0.125f);
}

// 최대 수로 줄인 기준의 수를 쓰고, 종료 기준이 쓰지 않는 비율은 두며, 결과는 1을 넘지 않는다.
TEST(MeshLodEditing_RemoveLodRatioLimits) {
    const uint32 authored[] = {100, 4000};
    for (const uint32 triangles : authored) {
        SystemAllocator allocator;
        StaticMesh mesh(allocator);
        const float sizes[] = {1.0f, 0.5f, 0.25f};
        REQUIRE(AddLods(mesh, sizes));
        mesh.sourceLods[0].source.triangleCount = triangles;
        mesh.sourceLods[0].source.vertexCount = triangles;
        mesh.sourceLods[1].source.triangleCount = 2000;
        mesh.sourceLods[1].source.vertexCount = 2000;
        mesh.sourceLods[1].reduction.maxTriangles = 1000;
        mesh.sourceLods[1].reduction.baseLod = 1;
        mesh.sourceLods[2].hasSource = false;
        mesh.sourceLods[2].reduction.baseLod = 1;
        mesh.sourceLods[2].reduction.percentTriangles = 0.5f;
        mesh.sourceLods[2].reduction.percentVertices = 0.75f;
        REQUIRE(RemoveStaticMeshLod(mesh, 1));
        CHECK(mesh.sourceLods[1].reduction.percentTriangles == (triangles == 100 ? 1.0f : 0.125f));
        CHECK(mesh.sourceLods[1].reduction.percentVertices == 0.75f);
    }
}

// 축소기는 정적 메시에만 있다.
TEST(MeshLodEditing_ReductionAvailable) {
    CHECK(IsStaticMeshReductionAvailable());
    CHECK(!IsSkeletalMeshReductionAvailable());
}

} // namespace mesh_lod_editing_tests_file
