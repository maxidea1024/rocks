// 스킨 메시 LOD 설정 편집 시험이다(Docs/Design/MeshEditor 19.2–19.4절): 축소 설정과 LOD 수 쓰기,
// baked 지우기, 섹션 값·머티리얼 맵·천 옮기기, LOD와 형상 지우기.
#include "SkeletalMeshReductionScene.h"

#include <Base/InitializerList.h>
#include <MeshTools/MeshSectionEditing.h>
#include <MeshTools/SkeletalMeshLodEditing.h>

using namespace rocks;
namespace skeletal_mesh_lod_editing_tests_file {

namespace {

using namespace rocks::skinned_mesh_test;
using namespace rocks::test::skeletal_mesh_reduction_test;
using rocks::test::skeletal_mesh_cook_test::AddCape;
using rocks::test::skeletal_mesh_cook_test::CookAndLoad;
using rocks::test::skeletal_mesh_cook_test::CookOut;
using rocks::test::skeletal_mesh_cook_test::Loaded;

using Groups = Span<const SkeletalLodGroupNames>;

constexpr AssetId ClipAsset{Guid{0x4c4f444500000000ull, 1}};
constexpr AssetId OverrideAsset{Guid{0x4c4f444500000000ull, 2}};
constexpr StringView BodyHat[] = {"Body", "Hat"};
constexpr StringView HatBody[] = {"Hat", "Body"};
constexpr StringView BodyCape[] = {"Body", "Cape"};

SkeletalMeshReductionSettings Reduction(int32 base, float percent) noexcept {
    SkeletalMeshReductionSettings settings;
    settings.baseLod = base;
    settings.percentTriangles = percent;
    return settings;
}

SkeletalMeshReductionSettings NotReduced(int32 base) noexcept {
    SkeletalMeshReductionSettings settings = Reduction(base, 1.0f);
    settings.percentVertices = 1.0f;
    return settings;
}

// 메시를 고친다. fn 안에서 REQUIRE를 쓸 수 있다.
template <class Fn>
bool EditMesh(CookScene& scene, Fn&& fn) noexcept {
    return scene.Edit([&](SkeletalMesh& mesh) noexcept {
        fn(mesh);
        return true;
    });
}

// LOD 하나의 축소 설정을 쓴다.
Result<bool> Write(SkeletalMesh& mesh, uint32 lod, const SkeletalMeshReductionSettings& reduction,
                   Groups groups, Array<LostClothBinding>& lost) noexcept {
    const SkeletalMeshLodChange change{.lod = lod, .reduction = reduction};
    return ApplySkeletalMeshLodSettings(mesh,
                                        {.lodCount = {},
                                         .changes = Span<const SkeletalMeshLodChange>(&change, 1),
                                         .groups = groups},
                                        lost);
}

Result<bool> SetCount(SkeletalMesh& mesh, uint32 count, Array<LostClothBinding>& lost) noexcept {
    return ApplySkeletalMeshLodSettings(mesh, {.lodCount = count, .changes = {}, .groups = {}},
                                        lost);
}

bool StoreSheetOf(CookScene& scene, MeshSourceData& out, uint32 cells, bool swapped) noexcept {
    MeshSource sheet(scene.allocator);
    return BuildSheet(sheet, cells, swapped) && sheet.Store(scene.sourceBulk, scene.names, out);
}

// lod를 제 원본을 그대로 쓰는 LOD로 만든다.
bool MakeAuthored(CookScene& scene, SkeletalMesh& mesh, uint32 lod, uint32 cells = SheetCells,
                  bool swapped = false) noexcept {
    SkeletalMeshSourceLod& source = mesh.sourceLods[lod];
    source.hasSource = true;
    source.reduction = NotReduced(static_cast<int32>(lod));
    return StoreSheetOf(scene, source.source, cells, swapped);
}

usize EntryCount(const SkeletalMesh& mesh, int32 lod) noexcept {
    usize count = 0;
    for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
        count += entry.lod == lod ? 1u : 0u;
    }

    return count;
}

MeshSectionInfoEntry NoShadow(int32 lod, int32 section, int32 material) noexcept {
    MeshSectionInfoEntry entry = EntryFor(lod, section, material);
    entry.info.castShadow = false;
    return entry;
}

bool Near(float left, double right) noexcept {
    return math::Abs(static_cast<double>(left) - right) < 1e-4;
}

} // namespace

// 같은 값이면 거짓이고, 화면에 없는 필드만 다르면 baked를 남기고, 보이는 필드가 다르면 지운다.
TEST(SkeletalMeshLodEditing_WritesSettings) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 1));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
        lod.hasBakedSource = true;
        REQUIRE(StoreSheetOf(scene, lod.bakedSource, 8, false));
        auto same = Write(mesh, 1, lod.reduction, {}, lost);
        CHECK(same && !same.Value() && lod.hasBakedSource);
        SkeletalMeshReductionSettings settings = lod.reduction;
        settings.volumeImportance = 3.0f;
        auto hidden = Write(mesh, 1, settings, {}, lost);
        CHECK(hidden && hidden.Value() && lod.hasBakedSource &&
              lod.reduction.volumeImportance == 3.0f);
        settings.lockEdges = true;
        auto shown = Write(mesh, 1, settings, {}, lost);
        CHECK(shown && shown.Value() && !lod.hasBakedSource &&
              lod.bakedSource.polygonGroupCount == 0 && lod.reduction.lockEdges);
    }));
}

TEST(SkeletalMeshLodEditing_RejectsBadEdits) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 2));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        const auto invalid = [](const auto& result) noexcept {
            return !result && result.Error() == ErrorCode::InvalidArgument;
        };
        CHECK(invalid(Write(mesh, 3, Reduction(0, 0.1f), {}, lost)));
        // 기준은 앞 LOD거나, 제 원본이 있을 때의 자기 번호다.
        CHECK(invalid(Write(mesh, 1, Reduction(1, 0.1f), {}, lost)));
        CHECK(invalid(Write(mesh, 1, Reduction(2, 0.1f), {}, lost)));
        CHECK(invalid(Write(mesh, 1, Reduction(-1, 0.1f), {}, lost)));
        CHECK(invalid(SetCount(mesh, 0, lost)));
        CHECK(invalid(SetCount(mesh, SkeletalMeshMaxLods + 1, lost)));
        CHECK(invalid(RemoveSkeletalMeshLod(mesh, 0, {}, lost)));
        CHECK(invalid(RemoveSkeletalMeshLod(mesh, 3, {}, lost)));
        CHECK(invalid(RemoveSkeletalMeshLodGeometry(mesh, 0, {}, lost)));
        CHECK(invalid(RemoveSkeletalMeshLodGeometry(mesh, 1, {}, lost)));
        CHECK(invalid(RemoveSkeletalMeshLodGeometry(mesh, 3, {}, lost)));
        CHECK(mesh.sourceLods.Size() == 3 && mesh.sourceLods[0].hasSource &&
              mesh.sourceLods[1].reduction.percentTriangles == 0.5f);
        mesh.sourceLods.Clear();
        CHECK(invalid(SetCount(mesh, 2, lost)));
    }));
}

// 늘린 첫 LOD는 앞 LOD의 1/4이고, 그 뒤는 앞 LOD의 설정에서 비율만 절반이다. 없는 LOD를 가리키던
// 섹션 정보는 새 LOD에 붙지 않는다.
TEST(SkeletalMeshLodEditing_AddsLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 3, 1) && AddCape(scene));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& base = mesh.sourceLods[0];
        base.screenSize.defaultValue = 0.8f;
        base.lodHysteresis = 0.03f;
        base.weightOfPrioritization = 4.0f;
        REQUIRE(base.bonesToRemove.TryPushBack(mesh.bones.bones[3].name) &&
                base.bonesToPrioritize.TryPushBack(mesh.bones.bones[2].name) &&
                base.lodMaterialMap.TryPushBack(2) && base.sectionsToPrioritize.TryPushBack(1) &&
                base.bakePose.TryAssign(ClipAsset, "") &&
                base.bakePoseOverride.TryAssign(OverrideAsset, "") &&
                mesh.sectionInfo.TryPushBack(EntryFor(1, 0, 1)));
        auto grown = SetCount(mesh, 3, lost);
        REQUIRE(grown && grown.Value() && mesh.sourceLods.Size() == 3);
        CHECK(mesh.sectionInfo.IsEmpty() && lost.IsEmpty());
        const SkeletalMeshSourceLod& first = mesh.sourceLods[1];
        const SkeletalMeshSourceLod& second = mesh.sourceLods[2];
        CHECK(!first.hasSource && first.reduction.baseLod == 0 &&
              first.reduction.percentTriangles == 0.25f &&
              first.reduction.percentVertices == 0.25f);
        CHECK(!second.hasSource && second.reduction.baseLod == 0 &&
              second.reduction.percentTriangles == 0.125f &&
              second.reduction.percentVertices == 0.125f);
        CHECK(first.screenSize.defaultValue == 0.4f && second.screenSize.defaultValue == 0.2f);
        for (const uint32 lod : {1u, 2u}) {
            const SkeletalMeshSourceLod& made = mesh.sourceLods[lod];
            REQUIRE(made.bonesToRemove.Size() == 1 && made.bonesToPrioritize.Size() == 1 &&
                    made.lodMaterialMap.Size() == 1);
            CHECK(made.lodHysteresis == 0.03f && made.weightOfPrioritization == 4.0f &&
                  made.bonesToRemove[0] == mesh.bones.bones[3].name &&
                  made.bonesToPrioritize[0] == mesh.bones.bones[2].name &&
                  made.lodMaterialMap[0] == 2 && made.clothBindings.IsEmpty());
            CHECK(made.sectionsToPrioritize.Size() == 1 && made.sectionsToPrioritize[0] == 1 &&
                  made.bakePose.asset == ClipAsset && made.bakePoseOverride.asset == OverrideAsset);
        }

        const Array<int32>& map = mesh.clothing[0].lodMap;
        REQUIRE(map.Size() == 3);
        CHECK(map[0] == 0 && map[1] == ClothNoLod && map[2] == ClothNoLod);
    }));
}

// 앞 LOD의 baked 원본과 새 LOD의 원본이 묶음 차례가 다르면 머티리얼 맵은 이름을 따라간다. 짝이 없는
// 묶음은 기준 LOD의 값이다.
TEST(SkeletalMeshLodEditing_AddedLodMapsMaterialsByName) {
    constexpr StringView HatCape[] = {"Hat", "Cape"};
    for (const bool paired : {true, false}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 14, 2));
        Array<LostClothBinding> lost(scene.allocator);
        REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
            SkeletalMeshSourceLod& baked = mesh.sourceLods[1];
            baked.hasBakedSource = true;
            REQUIRE(StoreSheetOf(scene, baked.bakedSource, 8, true));
            for (const int32 slot : {2, 0}) {
                REQUIRE(baked.lodMaterialMap.TryPushBack(slot) &&
                        mesh.sourceLods[0].lodMaterialMap.TryPushBack(1));
            }

            // 섹션 0(Hat)이다. 새 LOD에서는 1이다.
            REQUIRE(baked.sectionsToPrioritize.TryPushBack(0));

            const Span<const StringView> bakedNames =
                paired ? Span<const StringView>(HatBody) : Span<const StringView>(HatCape);
            const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                                   {.source = {}, .bakedSource = bakedNames}};
            REQUIRE(ApplySkeletalMeshLodSettings(
                mesh, {.lodCount = 4, .changes = {}, .groups = names}, lost));
            for (const uint32 lod : {2u, 3u}) {
                const Array<int32>& map = mesh.sourceLods[lod].lodMaterialMap;
                REQUIRE(map.Size() == 2 && mesh.sourceLods[lod].reduction.baseLod == 0);
                CHECK(map[0] == (paired ? 0 : 1) && map[1] == 2);
                const Array<int32>& priorities = mesh.sourceLods[lod].sectionsToPrioritize;
                CHECK(priorities.Size() == 1 && priorities[0] == 1);
            }
        }));
    }
}

// LOD 0을 줄이던 LOD가 제 원본으로 돌아오면, 이어받던 값이 이름을 따라 자기 값으로 적힌다. 빠졌던
// 섹션은 돌아오지 않는다.
TEST(SkeletalMeshLodEditing_ReturnsToItsOwnSource) {
    for (const bool hidden : {true, false}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 15, 2));
        Array<LostClothBinding> lost(scene.allocator);
        REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
            REQUIRE(MakeAuthored(scene, mesh, 1, SheetCells, true));
            mesh.sourceLods[1].reduction = Reduction(0, 0.5f);
            MeshSectionInfoEntry hat = EntryFor(0, 1, 1);
            hat.info.disabled = hidden;
            hat.info.generateUpToLodIndex = hidden ? -1 : 0;
            REQUIRE(mesh.sectionInfo.TryPushBack(NoShadow(0, 0, 2)) &&
                    mesh.sectionInfo.TryPushBack(hat));
            const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                                   {.source = HatBody, .bakedSource = {}}};
            REQUIRE(Write(mesh, 1, NotReduced(1), names, lost));
            CHECK(SkeletalMeshSectionLod(mesh, 1) == 1 && EntryCount(mesh, 0) == 2);
            const MeshSectionInfo first = SkeletalMeshSectionInfoForEdit(mesh, 1, 0);
            const MeshSectionInfo second = SkeletalMeshSectionInfoForEdit(mesh, 1, 1);
            CHECK(first.materialIndex == 1 && first.castShadow && first.disabled);
            CHECK(second.materialIndex == 2 && !second.castShadow && !second.disabled);
        }));
    }
}

// 다른 LOD를 줄이던 LOD 뒤에는 그 설정의 사본이 온다(바꾼 설정과 함께 적용).
TEST(SkeletalMeshLodEditing_CopiesTheReductionBefore) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 4, 2));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshLodChange change{.lod = 1, .reduction = Reduction(0, 0.4f)};
        change.reduction.percentVertices = 0.6f;
        change.reduction.maxBonesPerVertex = 2;
        change.reduction.remapMorphTargets = true;
        auto grown = ApplySkeletalMeshLodSettings(
            mesh,
            {.lodCount = 3, .changes = Span<const SkeletalMeshLodChange>(&change, 1), .groups = {}},
            lost);
        REQUIRE(grown && mesh.sourceLods.Size() == 3);
        const SkeletalMeshReductionSettings& made = mesh.sourceLods[2].reduction;
        CHECK(made.baseLod == 0 && made.percentTriangles == 0.2f && made.percentVertices == 0.3f &&
              made.maxBonesPerVertex == 2 && made.remapMorphTargets);
    }));
}

TEST(SkeletalMeshLodEditing_DropsLastLods) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 5) && AddCape(scene));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        for (const int32 lod : {0, 1, 2}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(EntryFor(lod, 0, 1)));
        }

        auto changed = SetCount(mesh, 1, lost);
        CHECK(changed && changed.Value() && mesh.sourceLods.Size() == 1);
        CHECK(mesh.sectionInfo.Size() == 1 && mesh.sectionInfo[0].lod == 0);
        CHECK(mesh.clothing[0].lodMap.Size() == 1 && mesh.clothing[0].lodMap[0] == 0);
        CHECK(lost.IsEmpty());
    }));
}

// 제 원본을 쓰던 LOD가 묶음 차례가 다른 LOD 0을 줄이게 되면, 섹션 값·머티리얼 맵·천이 이름을
// 따라간다. 그 LOD를 줄이는 LOD도 같다. 값을 이어받던 LOD는 계속 이어받는다.
TEST(SkeletalMeshLodEditing_MovesSectionsByName) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 6, 4) && AddCape(scene));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(MakeAuthored(scene, mesh, 1, SheetCells, true));
        // 섹션 0이 Hat이다. LOD 2는 제 값을, LOD 3은 LOD 2의 값을 쓴다.
        for (const MeshSectionInfoEntry& entry :
             {NoShadow(1, 0, 2), EntryFor(1, 1, 0), EntryFor(2, 0, 1), NoShadow(2, 1, 2),
              EntryFor(3, 0, 0)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        REQUIRE(mesh.sourceLods[1].lodMaterialMap.TryPushBack(1) &&
                mesh.sourceLods[1].sectionsToPrioritize.TryPushBack(0) &&
                mesh.sourceLods[1].sectionsToPrioritize.TryPushBack(5) &&
                mesh.sourceLods[2].sectionsToPrioritize.TryPushBack(1));
        CHECK(SkeletalMeshSectionLod(mesh, 2) == 2 && SkeletalMeshSectionLod(mesh, 3) == 2);
        // 마지막 LOD(3)의 천은 섹션 0(Hat)에 묶였다.
        REQUIRE(mesh.sourceLods[3].clothBindings.Size() == 1);
        const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                               {.source = HatBody, .bakedSource = {}}};
        auto changed = Write(mesh, 1, Reduction(0, 0.5f), names, lost);
        REQUIRE(changed && changed.Value());
        CHECK(lost.IsEmpty());
        const MeshSectionInfo body = SkeletalMeshSectionInfoForEdit(mesh, 1, 0);
        const MeshSectionInfo hat = SkeletalMeshSectionInfoForEdit(mesh, 1, 1);
        CHECK(body.materialIndex == 0 && body.castShadow && hat.materialIndex == 2 &&
              !hat.castShadow && SkeletalMeshSectionLod(mesh, 1) == 1);
        for (const uint32 lod : {2u, 3u}) {
            const MeshSectionInfo first = SkeletalMeshSectionInfoForEdit(mesh, lod, 0);
            const MeshSectionInfo second = SkeletalMeshSectionInfoForEdit(mesh, lod, 1);
            CHECK(first.materialIndex == 2 && !first.castShadow && second.materialIndex == 1 &&
                  second.castShadow && SkeletalMeshSectionLod(mesh, lod) == 2);
        }

        CHECK(EntryCount(mesh, 3) == 0);
        const Array<int32>& map = mesh.sourceLods[1].lodMaterialMap;
        REQUIRE(map.Size() == 2);
        CHECK(map[0] == SkeletalMeshNoMaterialRemap && map[1] == 1);
        // 우선 섹션도 이름을 따라가고, 없는 번호는 빠진다.
        const Array<int32>& own = mesh.sourceLods[1].sectionsToPrioritize;
        const Array<int32>& follower = mesh.sourceLods[2].sectionsToPrioritize;
        CHECK(own.Size() == 1 && own[0] == 1 && follower.Size() == 1 && follower[0] == 0);
        REQUIRE(mesh.sourceLods[3].clothBindings.Size() == 1);
        CHECK(mesh.sourceLods[3].clothBindings[0].section == 1 && mesh.clothing[0].lodMap[3] == 1 &&
              mesh.sourceLods[0].clothBindings.Size() == 1);
    }));
}

// 짝이 없는 묶음의 값은 기준 LOD의 것이고, 그 묶음의 천은 떨어진다. 이름을 모르면 번호로 짝짓는다.
TEST(SkeletalMeshLodEditing_UnpairedSectionsUseTheBase) {
    for (const bool named : {true, false}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 7, 2) && AddCape(scene));
        Array<LostClothBinding> lost(scene.allocator);
        REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
            REQUIRE(MakeAuthored(scene, mesh, 1));
            for (const MeshSectionInfoEntry& entry :
                 {NoShadow(0, 1, 2), EntryFor(1, 0, 1), EntryFor(1, 1, 0)}) {
                REQUIRE(mesh.sectionInfo.TryPushBack(entry));
            }

            REQUIRE(mesh.sourceLods[0].lodMaterialMap.TryPushBack(SkeletalMeshNoMaterialRemap) &&
                    mesh.sourceLods[0].lodMaterialMap.TryPushBack(1));
            // LOD 1은 {Hat, Cape}가 아니라 {Body, Cape}이고, 천은 섹션 1에 묶는다.
            mesh.sourceLods[1].clothBindings[0].section = 1;
            const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                                   {.source = BodyCape, .bakedSource = {}}};
            REQUIRE(Write(mesh, 1, Reduction(0, 0.5f), named ? Groups(names) : Groups{}, lost));
            const MeshSectionInfo second = SkeletalMeshSectionInfoForEdit(mesh, 1, 1);
            CHECK(SkeletalMeshSectionInfoForEdit(mesh, 1, 0).materialIndex == 1);
            const Array<int32>& map = mesh.sourceLods[1].lodMaterialMap;
            if (named) {
                CHECK(second.materialIndex == 2 && !second.castShadow);
                REQUIRE(map.Size() == 2 && lost.Size() == 1);
                CHECK(map[1] == 1 && lost[0].lod == 1 && lost[0].cloth == 0);
                CHECK(mesh.sourceLods[1].clothBindings.IsEmpty() &&
                      mesh.clothing[0].lodMap[1] == ClothNoLod);
            } else {
                CHECK(second.materialIndex == 0 && second.castShadow && map.IsEmpty() &&
                      lost.IsEmpty() && mesh.sourceLods[1].clothBindings.Size() == 1);
            }
        }));
    }
}

// LOD 0의 baked를 지워 LOD 0의 묶음 차례가 바뀌어도, 그 값을 물려받던 다른 LOD는 제 값을 지킨다.
// 일부만 적었던 baked LOD의 값도 줄이는 LOD가 된 뒤 남는다.
TEST(SkeletalMeshLodEditing_KeepsValuesReadFromLodZero) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 8));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& base = mesh.sourceLods[0];
        base.reduction = Reduction(0, 0.5f);
        base.hasBakedSource = true;
        REQUIRE(StoreSheetOf(scene, base.bakedSource, 8, true) && MakeAuthored(scene, mesh, 1));
        SkeletalMeshSourceLod& last = mesh.sourceLods[2];
        last.hasBakedSource = true;
        REQUIRE(StoreSheetOf(scene, last.bakedSource, 8, false));
        for (const MeshSectionInfoEntry& entry :
             {NoShadow(0, 0, 2), EntryFor(0, 1, 1), EntryFor(2, 1, 0)}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }

        const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = HatBody},
                                               {.source = BodyHat, .bakedSource = {}},
                                               {.source = {}, .bakedSource = BodyHat}};
        const SkeletalMeshLodChange changes[] = {{.lod = 0, .reduction = Reduction(0, 0.3f)},
                                                 {.lod = 2, .reduction = Reduction(1, 0.3f)}};
        REQUIRE(ApplySkeletalMeshLodSettings(
            mesh, {.lodCount = {}, .changes = changes, .groups = names}, lost));
        // LOD 0은 {Body, Hat}이 되어 값이 바뀐 자리로 간다.
        CHECK(SkeletalMeshSectionInfoForEdit(mesh, 0, 0).materialIndex == 1 &&
              SkeletalMeshSectionInfoForEdit(mesh, 0, 1).materialIndex == 2);
        CHECK(!SkeletalMeshSectionInfoForEdit(mesh, 0, 1).castShadow);
        const MeshSectionInfo kept = SkeletalMeshSectionInfoForEdit(mesh, 1, 0);
        CHECK(kept.materialIndex == 2 && !kept.castShadow &&
              SkeletalMeshSectionInfoForEdit(mesh, 1, 1).materialIndex == 1);
        CHECK(SkeletalMeshSectionLod(mesh, 2) == 2 &&
              SkeletalMeshSectionInfoForEdit(mesh, 2, 0).materialIndex == 2 &&
              SkeletalMeshSectionInfoForEdit(mesh, 2, 1).materialIndex == 0);
    }));
}

// 제 원본을 줄이던 LOD를 지우면 그것을 줄이던 LOD가 원본을 물려받는다. 쿠킹한 뒤 LOD의 크기와
// 섹션은 전과 같다.
TEST(SkeletalMeshLodEditing_RemovedLodHandsOverItsSource) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 9, 4) && AddCape(scene));
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(MakeAuthored(scene, mesh, 1, 12, true));
        SkeletalMeshSourceLod& gone = mesh.sourceLods[1];
        gone.reduction = Reduction(1, 0.8f);
        gone.build.useHighPrecisionSkinWeights = true;
        gone.importedWithBase = true;
        REQUIRE(gone.importFile.path.TryAssign("Lods/Body.fbx") &&
                gone.morphFiles.TryPushBack(SkeletalMeshMorphFile(scene.allocator)));
        // LOD 3도 LOD 1을 줄인다. 섹션 1은 LOD 1에서 껐다.
        mesh.sourceLods[3].reduction = Reduction(1, 0.25f);
        MeshSectionInfoEntry off = EntryFor(1, 1, 1);
        off.info.disabled = true;
        for (const MeshSectionInfoEntry& entry : {NoShadow(1, 0, 2), off}) {
            REQUIRE(mesh.sectionInfo.TryPushBack(entry));
        }
    }));
    SkeletalMeshCookProcessor processor;
    CookOut before(scene.allocator);
    Loaded beforeLoaded;
    const SkeletalMesh* old = CookAndLoad(scene, processor, before, beforeLoaded);
    REQUIRE(old != nullptr && old->renderData.lods.Size() == 4);
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(RemoveSkeletalMeshLod(mesh, 1, {}, lost) && mesh.sourceLods.Size() == 3);
        const SkeletalMeshSourceLod& heir = mesh.sourceLods[1];
        CHECK(heir.hasSource && heir.reduction.baseLod == 1 && heir.importedWithBase &&
              heir.build.useHighPrecisionSkinWeights && heir.morphFiles.Size() == 1 &&
              heir.importFile.path.View() == StringView("Lods/Body.fbx") &&
              heir.source.triangleCount == 12u * 12 * 2 &&
              Near(heir.reduction.percentTriangles, 0.4));
        const SkeletalMeshSourceLod& other = mesh.sourceLods[2];
        // 지운 LOD(원본의 0.8)의 1/4은 물려받은 LOD(원본의 0.4)의 1/2이다.
        CHECK(!other.hasSource && other.reduction.baseLod == 1 &&
              Near(other.reduction.percentTriangles, 0.5));
        for (const uint32 lod : {1u, 2u}) {
            const MeshSectionInfo first = SkeletalMeshSectionInfoForEdit(mesh, lod, 0);
            CHECK(first.materialIndex == 2 && !first.castShadow &&
                  SkeletalMeshSectionInfoForEdit(mesh, lod, 1).disabled);
        }

        const Array<int32>& map = mesh.clothing[0].lodMap;
        REQUIRE(map.Size() == 3 && lost.IsEmpty());
        CHECK(map[0] == 0 && map[1] == ClothNoLod && map[2] == 1);
        CHECK(mesh.sourceLods[2].clothBindings.Size() == 1);
    }));
    CookOut after(scene.allocator);
    Loaded afterLoaded;
    const SkeletalMesh* now = CookAndLoad(scene, processor, after, afterLoaded);
    REQUIRE(now != nullptr && now->renderData.lods.Size() == 3);
    for (const uint32 lod : {1u, 2u}) {
        const SkinnedRenderLod& was = old->renderData.lods[lod + 1];
        const SkinnedRenderLod& is = now->renderData.lods[lod];
        REQUIRE(is.sections.Size() == SheetSections);
        const uint32 wanted = Triangles(was);
        CHECK(Triangles(is) <= wanted * 115 / 100 && Triangles(is) >= wanted * 80 / 100);
        CHECK(is.sections[1].triangleCount == 0 && was.sections[1].triangleCount == 0);
        CHECK(is.sections[0].materialIndex == was.sections[0].materialIndex &&
              is.sections[0].castShadow == was.sections[0].castShadow);
        CHECK(is.clothSections.Size() == was.clothSections.Size());
    }
}

// 다른 LOD를 줄인 LOD를 지우면 뒤 LOD는 그 기준을 줄이고 크기가 남는다. 번호를 넘어선 기준과 섹션
// 정보도 당겨진다. generateUpToLodIndex로 빠졌던 섹션은 번호가 당겨져도 돌아오지 않는다.
TEST(SkeletalMeshLodEditing_RemovedReducedLodKeepsSizes) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 10, 4));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        MeshSectionInfoEntry upTo = EntryFor(0, 1, 1);
        upTo.info.generateUpToLodIndex = 1;
        REQUIRE(mesh.sectionInfo.TryPushBack(upTo));
        mesh.sourceLods[2].reduction.terminationCriterion =
            SkeletalMeshReductionTermination::TrianglesOrVertices;
        mesh.sourceLods[2].reduction.percentVertices = 0.4f;
        REQUIRE(RemoveSkeletalMeshLod(mesh, 1, {}, lost) && mesh.sourceLods.Size() == 3);
        const SkeletalMeshReductionSettings& first = mesh.sourceLods[1].reduction;
        CHECK(first.baseLod == 0 && Near(first.percentTriangles, 0.25) &&
              Near(first.percentVertices, 0.2));
        const SkeletalMeshReductionSettings& second = mesh.sourceLods[2].reduction;
        CHECK(second.baseLod == 1 && second.percentTriangles == 0.5f &&
              second.percentVertices == 1.0f);
        const MeshSectionInfo dropped = SkeletalMeshSectionInfoForEdit(mesh, 1, 1);
        CHECK(dropped.disabled && dropped.generateUpToLodIndex == 1 &&
              !SkeletalMeshSectionInfoForEdit(mesh, 0, 1).disabled);
        CHECK(!mesh.sourceLods[1].hasSource && !mesh.sourceLods[2].hasSource);
    }));
}

// 뒤 LOD는 앞자리의 화면 크기를 받는다. 전에 결과를 줄이지 않던 절대 수는 전의 결과까지 줄어,
// 기준이 커져도 결과가 커지지 않는다.
TEST(SkeletalMeshLodEditing_RemovedLodKeepsScreensAndLimits) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 16, 4));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        constexpr float screens[] = {1.0f, 0.5f, 0.25f, 0.1f};
        for (usize lod = 0; lod < 4; ++lod) {
            mesh.sourceLods[lod].screenSize.defaultValue = screens[lod];
        }

        SkeletalMeshReductionSettings& limited = mesh.sourceLods[2].reduction;
        limited.terminationCriterion =
            SkeletalMeshReductionTermination::AbsoluteTrianglesOrVertices;
        limited.maxTriangles = 400;
        limited.maxVertices = 4000;
        const uint32 vertices = mesh.sourceLods[0].source.vertexCount;
        REQUIRE(RemoveSkeletalMeshLod(mesh, 1, {}, lost));
        CHECK(mesh.sourceLods[0].screenSize.defaultValue == 1.0f &&
              mesh.sourceLods[1].screenSize.defaultValue == 0.5f &&
              mesh.sourceLods[2].screenSize.defaultValue == 0.25f);
        const SkeletalMeshReductionSettings& now = mesh.sourceLods[1].reduction;
        // 지운 LOD는 512개의 절반이었다.
        CHECK(now.baseLod == 0 && now.maxTriangles == 256 && now.maxVertices <= vertices / 2 &&
              now.maxVertices + 1 >= vertices / 2);
    }));
}

// 결과를 baked로 쓰는 LOD와 제 원본을 가진 LOD는 원본을 물려받지 않는다. 새 기준은 앞의 직접 만든
// LOD다.
TEST(SkeletalMeshLodEditing_RemovedLodWithoutHeir) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 11, 4));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(MakeAuthored(scene, mesh, 1, 8));
        SkeletalMeshSourceLod& baked = mesh.sourceLods[2];
        baked.hasBakedSource = true;
        REQUIRE(StoreSheetOf(scene, baked.bakedSource, 4, false));
        SkeletalMeshSourceLod& own = mesh.sourceLods[3];
        own.hasSource = true;
        REQUIRE(StoreSheetOf(scene, own.source, 6, false));
        own.reduction = Reduction(1, 0.5f);
        const uint32 ownTriangles = own.source.triangleCount;
        REQUIRE(RemoveSkeletalMeshLod(mesh, 1, {}, lost) && mesh.sourceLods.Size() == 3);
        CHECK(!mesh.sourceLods[1].hasSource && mesh.sourceLods[1].hasBakedSource &&
              mesh.sourceLods[1].reduction.baseLod == 0);
        // LOD 1의 128개는 LOD 0의 512개의 1/4이다.
        CHECK(Near(mesh.sourceLods[1].reduction.percentTriangles, 0.125));
        CHECK(mesh.sourceLods[2].hasSource && mesh.sourceLods[2].reduction.baseLod == 0 &&
              Near(mesh.sourceLods[2].reduction.percentTriangles, 0.125) &&
              mesh.sourceLods[2].source.triangleCount == ownTriangles);
    }));
}

// 형상을 지운 LOD는 앞 LOD를 줄이고 전의 크기를 목표로 삼는다. 기록도 지운다. 섹션 값은 이름을
// 따라간다.
TEST(SkeletalMeshLodEditing_RemovesGeometry) {
    for (const bool reduced : {false, true}) {
        CookScene scene;
        REQUIRE(scene.ready && MakeReduced(scene, 12));
        Array<LostClothBinding> lost(scene.allocator);
        REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
            REQUIRE(MakeAuthored(scene, mesh, 1, 8, true));
            SkeletalMeshSourceLod& lod = mesh.sourceLods[1];
            if (reduced) {
                lod.reduction = Reduction(1, 0.5f);
            }

            lod.importedWithBase = true;
            REQUIRE(lod.importFile.path.TryAssign("Lods/Body.fbx") &&
                    lod.morphFiles.TryPushBack(SkeletalMeshMorphFile(scene.allocator)));
            for (const MeshSectionInfoEntry& entry : {EntryFor(1, 0, 2), EntryFor(1, 1, 0)}) {
                REQUIRE(mesh.sectionInfo.TryPushBack(entry));
            }

            const SkeletalLodGroupNames names[] = {{.source = BodyHat, .bakedSource = {}},
                                                   {.source = HatBody, .bakedSource = {}}};
            REQUIRE(RemoveSkeletalMeshLodGeometry(mesh, 1, names, lost));
            CHECK(!lod.hasSource && lod.source.triangleCount == 0 && !lod.importedWithBase &&
                  lod.importFile.path.IsEmpty() && lod.morphFiles.IsEmpty());
            // 원본 128개, 기준 512개다.
            CHECK(lod.reduction.baseLod == 0 &&
                  Near(lod.reduction.percentTriangles, reduced ? 0.125 : 0.25));
            CHECK(SkeletalMeshSectionInfoForEdit(mesh, 1, 0).materialIndex == 0 &&
                  SkeletalMeshSectionInfoForEdit(mesh, 1, 1).materialIndex == 2);
            CHECK(mesh.sourceLods[2].reduction.baseLod == 1 &&
                  mesh.sourceLods[2].reduction.percentTriangles == 0.5f);
        }));
        SkeletalMeshCookProcessor processor;
        CookOut out(scene.allocator);
        Loaded loaded;
        const SkeletalMesh* mesh = CookAndLoad(scene, processor, out, loaded);
        REQUIRE(mesh != nullptr && mesh->renderData.lods.Size() == 3);
        const uint32 wanted = reduced ? 64 : 128;
        const uint32 made = Triangles(mesh->renderData.lods[1]);
        CHECK(made <= wanted && made >= wanted * 80 / 100);
    }
}

// 앞 LOD를 줄이는 설정에 baked만 있던 LOD는 설정이 그대로 쓰인다. 절대 수 기준은 수를 줄인다.
TEST(SkeletalMeshLodEditing_RemovesBakedGeometry) {
    CookScene scene;
    REQUIRE(scene.ready && MakeReduced(scene, 13));
    Array<LostClothBinding> lost(scene.allocator);
    REQUIRE(EditMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        SkeletalMeshSourceLod& baked = mesh.sourceLods[1];
        baked.hasBakedSource = true;
        REQUIRE(StoreSheetOf(scene, baked.bakedSource, 4, false));
        REQUIRE(RemoveSkeletalMeshLodGeometry(mesh, 1, {}, lost));
        CHECK(!baked.hasBakedSource && baked.reduction.baseLod == 0 &&
              baked.reduction.percentTriangles == 0.5f);
        // 자기 번호가 기준이던 baked LOD의 비율은 없는 원본의 것이라 전의 크기(32개)로 고친다.
        baked.hasBakedSource = true;
        baked.reduction = Reduction(1, 0.9f);
        REQUIRE(StoreSheetOf(scene, baked.bakedSource, 4, false));
        REQUIRE(RemoveSkeletalMeshLodGeometry(mesh, 1, {}, lost));
        CHECK(baked.reduction.baseLod == 0 && Near(baked.reduction.percentTriangles, 0.0625));
        // 정점 기준이면 정점 비율을 고친다.
        REQUIRE(MakeAuthored(scene, mesh, 1, 8));
        baked.reduction.terminationCriterion = SkeletalMeshReductionTermination::Vertices;
        const double wanted =
            static_cast<double>(baked.source.vertexCount) / mesh.sourceLods[0].source.vertexCount;
        REQUIRE(RemoveSkeletalMeshLodGeometry(mesh, 1, {}, lost));
        CHECK(Near(baked.reduction.percentVertices, wanted));
        baked.reduction = Reduction(0, 0.5f);
        REQUIRE(MakeAuthored(scene, mesh, 2, 8));
        SkeletalMeshReductionSettings& absolute = mesh.sourceLods[2].reduction;
        absolute.terminationCriterion = SkeletalMeshReductionTermination::AbsoluteTriangles;
        absolute.maxTriangles = 5000;
        REQUIRE(RemoveSkeletalMeshLodGeometry(mesh, 2, {}, lost));
        CHECK(absolute.maxTriangles == 128 && absolute.baseLod == 1);
    }));
}

} // namespace skeletal_mesh_lod_editing_tests_file
