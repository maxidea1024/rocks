#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshStagedSettings.h"
#include "MeshDetailsApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/EditorDisplayText.h>
#include <UiFramework/Controls/TextComboBox.h>

// 정적 메시 축소·LOD 수·Polyte 설정의 모으기와 적용 시험이다(Docs/Design/MeshEditor 18.9절).
namespace mesh_details_staged_tests_file {

using namespace mesh_details_test;
using Scope = MeshDetailsLayout::ApplyScope;

namespace {

constexpr StringView PolyteFields[] = {"virtualGeometry"};
constexpr StringView SlotFields[] = {"materialSlots"};

// 축소기가 있는 창의 Details다. 모든 LOD를 보인다.
struct Staged : Builds {
    explicit Staged(Scene& scene) noexcept : Builds(scene, true, true) {
    }

    uint64 ReductionKey(uint32 lod, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("ReductionSettings/{}", tag));
        return KeyOf(lod, path.View());
    }

    uint64 PolyteKey(StringView tag) noexcept {
        StringBuilder<> persist(allocator);
        CHECK(persist.TryAppendFormat("StaticMesh/Polyte Settings/{}", tag));
        return view->FindField(persist.View()).Key();
    }

    MeshReductionSettings StoredReduction(usize lod) noexcept {
        MeshReductionSettings value;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            value = mesh.sourceLods[lod].reduction;
            return true;
        }));
        return value;
    }

    VirtualGeometrySettings StoredPolyte() noexcept {
        VirtualGeometrySettings value;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            value = mesh.virtualGeometry;
            return true;
        }));
        return value;
    }

    usize LodsInMesh() noexcept {
        usize count = 0;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            count = mesh.sourceLods.Size();
            return true;
        }));
        return count;
    }

    bool StagePercent(uint32 lod, float percent) noexcept {
        const MeshReductionSettings* now = layout->FindReduction(lod);
        if (now == nullptr) {
            return false;
        }

        MeshReductionSettings next = *now;
        next.percentTriangles = percent;
        return layout->StageReduction(lod, next);
    }

    bool StagePolyteEnabled(bool enabled) noexcept {
        VirtualGeometrySettings next = *layout->FindPolyte();
        next.enabled = enabled;
        return layout->StagePolyte(next);
    }
};

ui::TextComboBox* AsCombo(const SharedPtr<ui::Element>& cell) noexcept {
    return ui::ElementCast<ui::TextComboBox>(cell.Get());
}

// 사용자처럼 콤보의 항목을 고른다.
bool Pick(ui::TextComboBox* combo, int32 index) noexcept {
    return combo != nullptr && combo->Select(index, ui::SelectionCause::Pointer).IsOk();
}

} // namespace

// 축소 묶음: 빌드 묶음 뒤·Remove LOD 앞, 처음 접힘, 행 차례와 이름. 원본 없는 LOD 1에도 있다.
TEST(MeshDetailsStaged_ReductionRows) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1, false));
    Staged details(scene);
    REQUIRE(details.ready);
    const uint64 category = details.CategoryOf("LOD 1");
    const uint32 rows = details.Source().ChildCount(category);
    REQUIRE(rows >= 2u);
    const uint64 group = details.KeyOf(1, "ReductionSettings");
    REQUIRE(group != 0u);
    CHECK(details.Source().ChildKey(category, rows - 2) == group);
    CHECK(details.Source().ChildKey(category, rows - 1) == details.KeyOf(1, "RemoveLOD"));
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(group, item));
    CHECK(ShowsAs(item.displayName.text, "Reduction Settings"));
    CHECK(!details.Source().InitialExpansion(item, false, true));

    const StringView tags[] = {"terminationCriterion", "percentTriangles", "maxTriangles",
                               "weldingThreshold",     "baseLod",          "ApplyChanges"};
    const StringView names[] = {"Termination",       "Percent Triangles", "Max Triangles Count",
                                "Welding Threshold", "Base LOD",          "Apply Changes"};
    REQUIRE(details.Source().ChildCount(group) == 6u);
    for (uint32 index = 0; index < 6; ++index) {
        const uint64 row = details.ReductionKey(1, tags[index]);
        CHECK(row != 0u && details.Source().ChildKey(group, index) == row);
        REQUIRE(details.Source().Describe(row, item));
        CHECK(ShowsAs(item.displayName.text, names[index]));
        CHECK(item.enabled);
    }
}

// 종료 기준을 고르면 행이 바뀌고 모은 값은 남는다. 메시는 그대로다.
TEST(MeshDetailsStaged_TerminationChangesRows) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StagePercent(0, 0.5f));
    SharedPtr<ui::Element> cell = details.Cell(details.ReductionKey(0, "terminationCriterion"));
    ui::TextComboBox* combo = AsCombo(cell);
    REQUIRE(combo != nullptr);
    CHECK(combo->OptionCount() == 3u && combo->SelectedIndex() == 0);
    REQUIRE(Pick(combo, 1));
    details.view->FlushPending();
    CHECK(details.layout->FindReduction(0)->terminationCriterion ==
          MeshReductionTermination::Vertices);
    CHECK(details.layout->FindReduction(0)->percentTriangles == 0.5f);
    CHECK(details.ReductionKey(0, "percentTriangles") == 0u);
    CHECK(details.ReductionKey(0, "percentVertices") != 0u);
    CHECK(details.ReductionKey(0, "maxVertices") != 0u);
    CHECK(details.StoredReduction(0).terminationCriterion == MeshReductionTermination::Triangles);

    cell = details.Cell(details.ReductionKey(0, "terminationCriterion"));
    REQUIRE(Pick(AsCombo(cell), 2));
    details.view->FlushPending();
    CHECK(details.ReductionKey(0, "percentTriangles") != 0u);
    CHECK(details.ReductionKey(0, "percentVertices") != 0u);
}

// 비율 칸은 0–100이고, Base LOD는 원본이 있으면 자기까지, 없으면 앞 LOD까지다.
TEST(MeshDetailsStaged_NumberRanges) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    REQUIRE(AddLods(scene, 1, false));
    Staged details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.ReductionKey(1, "percentTriangles"));
    ui::NumericEntryBox* percent = FindNumber(cell.Get());
    REQUIRE(percent != nullptr);
    CHECK(percent->Value() && percent->Value().Value() == 100.0);
    REQUIRE(TypeNumber(*percent, "30"));
    CHECK(details.layout->FindReduction(1)->percentTriangles == 0.3f);
    REQUIRE(TypeNumber(*percent, "250"));
    CHECK(details.layout->FindReduction(1)->percentTriangles == 1.0f);

    for (const uint32 lod : {1u, 2u}) {
        SharedPtr<ui::Element> baseCell = details.Cell(details.ReductionKey(lod, "baseLod"));
        ui::NumericEntryBox* base = FindNumber(baseCell.Get());
        REQUIRE(base != nullptr);
        REQUIRE(TypeNumber(*base, "7"));
        CHECK(details.layout->FindReduction(lod)->baseLod == 1);
    }
}

// 모으기: 메시·기록은 그대로고 LOD 쪽 단추만 켜진다. 되돌리면 꺼진다.
TEST(MeshDetailsStaged_ReductionStaging) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1, false));
    Staged details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> top = details.Cell(details.SettingsKey("ApplyChanges"));
    SharedPtr<ui::Element> build = details.Cell(details.BuildKey(0, "ApplyChanges"));
    SharedPtr<ui::Element> group = details.Cell(details.ReductionKey(1, "ApplyChanges"));
    SharedPtr<ui::Element> polyte = details.Cell(details.PolyteKey("ApplyChanges"));
    for (const auto* cell : {&top, &build, &group, &polyte}) {
        REQUIRE(ButtonIn(*cell) != nullptr);
        CHECK(!ButtonIn(*cell)->IsEnabled());
    }

    const uint64 revision = scene.boxDoc->Revision();
    REQUIRE(details.StagePercent(1, 0.25f));
    CHECK(details.layout->IsReductionStaged(1) && details.layout->IsApplyNeeded(Scope::Lods));
    CHECK(!details.layout->IsApplyNeeded(Scope::Polyte));
    CHECK(ButtonIn(top)->IsEnabled() && ButtonIn(build)->IsEnabled());
    CHECK(ButtonIn(group)->IsEnabled() && !ButtonIn(polyte)->IsEnabled());
    CHECK(details.StoredReduction(1).percentTriangles == 1.0f);
    CHECK(scene.boxDoc->Revision() == revision);
    REQUIRE(details.StagePercent(1, 1.0f));
    CHECK(!details.layout->IsApplyNeeded() && !ButtonIn(group)->IsEnabled());
}

// 적용: 빌드·축소·LOD 수가 실행 취소 하나로 쓰이고 Warning이 없다. 실행 취소·다시 하기에 LOD 범주와
// 칸이 따라온다.
TEST(MeshDetailsStaged_ApplyLodsUndoRedo) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StageNormals(0));
    REQUIRE(details.StagePercent(0, 0.5f));
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey("NumberOfLODs"));
    ui::NumericEntryBox* count = FindNumber(cell.Get());
    REQUIRE(count != nullptr);
    REQUIRE(TypeNumber(*count, "3"));
    CHECK(details.layout->IsLodCountStaged() && details.layout->ShownLodCount() == 3u);
    CHECK(details.layout->LodCount() == 1u && details.CategoryOf("LOD 1") == 0u);

    editor::TransactionHistory& history = scene.boxDoc->History();
    const usize before = history.UndoCount();
    WarningCapture logs;
    SharedPtr<ui::Element> apply = details.Cell(details.SettingsKey("ApplyChanges"));
    REQUIRE(ButtonIn(apply) != nullptr);
    Press(*ButtonIn(apply));
    details.view->FlushPending();
    CHECK(logs.Take() == 0u);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == StringView("Apply Changes"));
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(details.LodsInMesh() == 3u && details.CategoryOf("LOD 2") != 0u);
    CHECK(!details.Stored(0).recomputeNormals);
    CHECK(details.StoredReduction(0).percentTriangles == 0.5f);
    CHECK(details.StoredReduction(1).percentTriangles == 0.5f);
    CHECK(details.StoredReduction(2).percentTriangles == 0.25f);
    CHECK(details.StoredReduction(2).baseLod == 0);

    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 1u && details.CategoryOf("LOD 1") == 0u);
    CHECK(details.Stored(0).recomputeNormals);
    CHECK(details.layout->FindReduction(0)->percentTriangles == 1.0f);
    CHECK(details.layout->ShownLodCount() == 1u && !details.layout->IsApplyNeeded());
    REQUIRE(details.Redo());
    CHECK(details.LodsInMesh() == 3u && details.layout->ShownLodCount() == 3u);
    CHECK(logs.Take() == 0u);
}

// LOD 수를 줄이면 뒤 LOD와 그 섹션 정보가 없어지고, 그 LOD에 모은 값도 조용히 버린다.
TEST(MeshDetailsStaged_FewerLods) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 2));
    constexpr StringView InfoFields[] = {"sectionInfo"};
    bool added = true;
    REQUIRE(scene.EditBox(InfoFields, [&](StaticMesh& mesh) noexcept {
        MeshSectionInfoEntry entry;
        entry.lod = 2;
        added = mesh.sectionInfo.TryPushBack(entry).IsOk();
    }) && added);
    Staged details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StagePercent(2, 0.5f));
    REQUIRE(details.StageNormals(1));
    REQUIRE(details.layout->StageLodCount(2));
    WarningCapture logs;
    CHECK(details.layout->ApplyChanges(Scope::Lods));
    CHECK(logs.Take() == 0u);
    CHECK(details.LodsInMesh() == 2u && !details.Stored(1).recomputeNormals);
    const auto infoOfLastLod = [&]() noexcept {
        bool found = false;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
                found = found || entry.lod == 2;
            }

            return true;
        }));
        return found;
    };
    CHECK(!infoOfLastLod());
    REQUIRE(details.Undo());
    CHECK(details.LodsInMesh() == 3u && infoOfLastLod());
}

// LOD 수의 범위와 되돌리기, LOD가 없는 메시와 읽기 전용 문서다.
TEST(MeshDetailsStaged_LodCountLimits) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.layout->StageLodCount(100));
    CHECK(details.layout->ShownLodCount() == StaticMeshMaxLods);
    REQUIRE(details.layout->StageLodCount(0));
    CHECK(details.layout->ShownLodCount() == 1u && !details.layout->IsLodCountStaged());

    WarningCapture logs;
    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.RowEnabled(details.SettingsKey("NumberOfLODs")));
    CHECK(!details.RowEnabled(details.ReductionKey(0, "percentTriangles")));
    CHECK(!details.RowEnabled(details.PolyteKey("enabled")));
    CHECK(!details.layout->StageLodCount(2));
    CHECK(!details.StagePercent(0, 0.5f));
    CHECK(!details.StagePolyteEnabled(!details.StoredPolyte().enabled));
    CHECK(logs.Take() == 3u);
    scene.boxDoc->SetReadOnly(false);

    REQUIRE(
        scene.EditBox(StaticLodFields, [](StaticMesh& mesh) noexcept { mesh.sourceLods.Clear(); }));
    details.view->FlushPending();
    CHECK(!details.RowEnabled(details.SettingsKey("NumberOfLODs")));
    CHECK(!details.layout->StageLodCount(2));
    CHECK(logs.Take() == 1u);
}

// 밖에서 바뀔 때: 관련 없는 편집이면 그대로, 그 값이 바뀌면 그것만 Warning과 함께 버린다. LOD 수가
// 바뀌면 LOD 쪽을 모두 버리고 Polyte 설정은 남긴다.
TEST(MeshDetailsStaged_OutsideChanges) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    Staged details(scene);
    REQUIRE(details.ready);
    const bool polyte = details.StoredPolyte().enabled;
    REQUIRE(details.StagePercent(0, 0.5f));
    REQUIRE(details.StagePercent(1, 0.5f));
    REQUIRE(details.layout->StageLodCount(4));
    REQUIRE(details.StagePolyteEnabled(!polyte));
    WarningCapture logs;
    REQUIRE(scene.EditBox(SlotFields, [&](StaticMesh& mesh) noexcept {
        mesh.materialSlots[1].slotName = scene.Intern("Other");
    }));
    CHECK(details.layout->IsReductionStaged(0) && details.layout->IsReductionStaged(1));
    CHECK(logs.Take() == 0u);

    REQUIRE(scene.EditBox(StaticLodFields, [](StaticMesh& mesh) noexcept {
        mesh.sourceLods[1].reduction.weldingThreshold = 1.0f;
    }));
    CHECK(details.layout->IsReductionStaged(0) && !details.layout->IsReductionStaged(1));
    CHECK(details.layout->IsLodCountStaged());
    CHECK(logs.Take() == 1u);

    REQUIRE(AddLods(scene, 1));
    details.view->FlushPending();
    CHECK(!details.layout->IsApplyNeeded(Scope::Lods));
    CHECK(details.layout->ShownLodCount() == 3u);
    CHECK(details.layout->IsPolyteStaged());
    CHECK(logs.Take() == 2u);

    REQUIRE(scene.EditBox(PolyteFields,
                          [](StaticMesh& mesh) noexcept { mesh.virtualGeometry.lerpUvs = false; }));
    CHECK(!details.layout->IsPolyteStaged());
    CHECK(logs.Take() == 1u);
}

// 축소기가 없는 스킨 메시에는 묶음이 없고, 모으기도 거절한다.
TEST(MeshDetailsStaged_SkeletalWithoutReducer) {
    Scene scene;
    REQUIRE(scene.ready);
    Sections details(scene, MeshEditorKind::Skeletal, true, false);
    REQUIRE(details.ready);
    CHECK(details.KeyOf(1, "ReductionSettings") == 0u);
    CHECK(details.layout->FindReduction(1) == nullptr && details.layout->FindPolyte() == nullptr);
    WarningCapture logs;
    CHECK(!details.layout->StageReduction(1, MeshReductionSettings{}));
    CHECK(!details.layout->StageSkeletalReduction(1, SkeletalMeshReductionSettings{}));
    CHECK(!details.layout->StagePolyte(VirtualGeometrySettings{}));
    CHECK(!details.layout->StageLodCount(2));
    CHECK(logs.Take() == 4u);
}

// Polyte 범주: 행 차례와 켜짐. enabled가 꺼지면 다른 행이 꺼지고, 값에 따라 행과 알림이 생긴다.
TEST(MeshDetailsStaged_PolyteRows) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(PolyteFields, [](StaticMesh& mesh) noexcept {
        mesh.virtualGeometry = VirtualGeometrySettings{};
    }));
    Staged details(scene);
    REQUIRE(details.ready);
    const uint64 category = details.CategoryOf("Polyte Settings");
    REQUIRE(category != 0u);
    const StringView tags[] = {"enabled",
                               "explicitTangents",
                               "lerpUvs",
                               "positionPrecision",
                               "normalPrecision",
                               "targetMinimumResidencyInKb",
                               "keepPercentTriangles",
                               "trimRelativeError",
                               "generateFallback",
                               "fallbackTarget",
                               "displacementUvChannel",
                               "maxEdgeLengthFactor",
                               "shapePreservation",
                               "ApplyChanges"};
    REQUIRE(details.Source().ChildCount(category) == 14u);
    for (uint32 index = 0; index < 14; ++index) {
        const uint64 row = details.PolyteKey(tags[index]);
        CHECK(row != 0u && details.Source().ChildKey(category, index) == row);
        CHECK(details.RowEnabled(row) == (index == 0 || index == 13));
    }

    CHECK(details.PolyteKey("virtualGeometry") == 0u);
    SharedPtr<ui::Element> enabled = details.Cell(details.PolyteKey("enabled"));
    REQUIRE(AsCheck(enabled) != nullptr);
    Press(*AsCheck(enabled));
    details.view->FlushPending();
    CHECK(details.layout->FindPolyte()->enabled && !details.StoredPolyte().enabled);
    CHECK(details.RowEnabled(details.PolyteKey("lerpUvs")));

    VirtualGeometrySettings next = *details.layout->FindPolyte();
    next.explicitTangents = true;
    next.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    next.shapePreservation = VirtualGeometryShapePreservation::Voxelize;
    // 꺼진 메시에는 알림이 없다(UE와 같다).
    next.enabled = false;
    REQUIRE(details.layout->StagePolyte(next));
    details.view->FlushPending();
    CHECK(details.PolyteKey("VoxelNotice") == 0u);
    next.enabled = true;
    REQUIRE(details.layout->StagePolyte(next));
    details.view->FlushPending();
    CHECK(details.PolyteKey("tangentPrecision") != 0u);
    CHECK(details.PolyteKey("fallbackPercentTriangles") != 0u);
    CHECK(details.PolyteKey("fallbackRelativeError") == 0u);
    const uint64 notice = details.PolyteKey("VoxelNotice");
    REQUIRE(notice != 0u);
    ui::PropertyGridItem item;
    REQUIRE(details.Source().Describe(notice, item));
    auto whole = details.Source().MakeWholeRowElement(item, scene.allocator);
    REQUIRE(whole);
    CHECK(FindText(whole.Value().Get(), "Voxels are not supported yet. The mesh is built with "
                                        "Preserve Area instead.") != nullptr);
}

// 콤보: 고른 항목의 값을 모은다. 목록에 없는 저장 값은 고르기 전까지 그대로다.
TEST(MeshDetailsStaged_PolyteChoices) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(PolyteFields, [](StaticMesh& mesh) noexcept {
        mesh.virtualGeometry = VirtualGeometrySettings{};
        mesh.virtualGeometry.enabled = true;
        mesh.virtualGeometry.normalPrecision = 3;
    }));
    Staged details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.PolyteKey("normalPrecision"));
    ui::TextComboBox* combo = AsCombo(cell);
    REQUIRE(combo != nullptr);
    // 5 bits가 가장 가깝다.
    CHECK(combo->SelectedIndex() == 1 && FindText(cell.Get(), "5 bits") != nullptr);
    CHECK(!details.layout->IsApplyNeeded());
    REQUIRE(Pick(combo, 0));
    CHECK(details.layout->FindPolyte()->normalPrecision == -1);
    REQUIRE(Pick(combo, 11));
    CHECK(details.layout->FindPolyte()->normalPrecision == 15);

    // 밖에서 바뀌면 살아 있는 콤보가 따라오고 그것은 편집이 아니다.
    WarningCapture logs;
    REQUIRE(scene.EditBox(
        PolyteFields, [](StaticMesh& mesh) noexcept { mesh.virtualGeometry.normalPrecision = 7; }));
    CHECK(logs.Take() == 1u);
    CHECK(combo->SelectedIndex() == 3 && !details.layout->IsApplyNeeded());
}

// 두 단추는 저마다의 값만 쓴다.
TEST(MeshDetailsStaged_ButtonsKeepScopes) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    const bool polyte = details.StoredPolyte().enabled;
    REQUIRE(details.StagePercent(0, 0.5f));
    REQUIRE(details.StagePolyteEnabled(!polyte));
    details.view->FlushPending();
    SharedPtr<ui::Element> polyteCell = details.Cell(details.PolyteKey("ApplyChanges"));
    SharedPtr<ui::Element> lodCell = details.Cell(details.ReductionKey(0, "ApplyChanges"));
    REQUIRE(ButtonIn(polyteCell) != nullptr && ButtonIn(lodCell) != nullptr);
    WarningCapture logs;
    Press(*ButtonIn(polyteCell));
    CHECK(details.StoredPolyte().enabled == !polyte);
    CHECK(details.StoredReduction(0).percentTriangles == 1.0f);
    CHECK(details.layout->IsReductionStaged(0) && !details.layout->IsPolyteStaged());

    REQUIRE(details.StagePolyteEnabled(polyte));
    details.view->FlushPending();
    lodCell = details.Cell(details.ReductionKey(0, "ApplyChanges"));
    REQUIRE(ButtonIn(lodCell) != nullptr);
    Press(*ButtonIn(lodCell));
    CHECK(details.StoredReduction(0).percentTriangles == 0.5f);
    CHECK(details.StoredPolyte().enabled == !polyte && details.layout->IsPolyteStaged());
    CHECK(logs.Take() == 0u);
}

// 닫기 물음의 Yes는 두 갈래를 실행 취소 하나로 쓴다.
TEST(MeshDetailsStaged_CloseAppliesBoth) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    const bool polyte = details.StoredPolyte().enabled;
    REQUIRE(details.StagePolyteEnabled(!polyte));
    CHECK(details.layout->HasUnapplied());
    REQUIRE(details.layout->StageLodCount(2));
    CloseQuestion question(details);
    const usize before = scene.boxDoc->History().UndoCount();
    WarningCapture logs;
    CHECK(question.Begin(*details.view) == ErrorCode::None);
    question.Answer(ui::AppReturnType::Yes);
    CHECK(question.closed && question.replies == 1u && logs.Take() == 0u);
    CHECK(details.StoredPolyte().enabled == !polyte && details.LodsInMesh() == 2u);
    CHECK(scene.boxDoc->History().UndoCount() == before + 1);
    REQUIRE(details.Undo());
    CHECK(details.StoredPolyte().enabled == polyte && details.LodsInMesh() == 1u);
}

// 줄인 LOD가 있으면 쿠킹 결과가 와야 자동 화면 크기를 끌 수 있고, 그 값이 옮겨진다.
TEST(MeshDetailsStaged_AutoScreenSizeNeedsResult) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1, false));
    Staged details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey("AutoComputeLOD"));
    ui::CheckBox* check = AsCheck(cell);
    REQUIRE(check != nullptr);
    WarningCapture logs;
    Press(*check);
    CHECK(details.AutoScreenSize() && check->GetState() == ui::CheckState::Checked);
    CHECK(logs.Take() == 1u);

    const MeshDetailsLayout::BuiltLod built[] = {
        {.triangles = 2, .vertices = 4, .screenSize = 1.0f},
        {.triangles = 1, .vertices = 3, .screenSize = 0.375f}};
    details.layout->SetBuiltLods(built);
    Press(*check);
    CHECK(!details.AutoScreenSize());
    CHECK(details.ScreenSize(0) == 1.0f && details.ScreenSize(1) == 0.375f);
    CHECK(logs.Take() == 0u);
}

// 고친 뒤 새 결과가 오기 전이면 앞 결과의 크기를 옮기지 않는다. LOD 머리의 수는 앞 결과의 것이다.
TEST(MeshDetailsStaged_AutoScreenSizeRejectsOldResult) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1, false));
    Staged details(scene);
    REQUIRE(details.ready);
    const MeshDetailsLayout::BuiltLod built[] = {
        {.triangles = 2, .vertices = 4, .screenSize = 1.0f},
        {.triangles = 1, .vertices = 3, .screenSize = 0.375f}};
    details.layout->SetBuiltLods(built);
    bool current = false;
    details.layout->SetBuiltLodsCurrent(MeshDetailsLayout::BuiltLodsCurrent::CreateLambda(
        [&current]() noexcept { return current; }));
    WarningCapture logs;
    details.layout->SetAutoScreenSize(false);
    CHECK(details.AutoScreenSize() && logs.Take() == 1u);
    CHECK(details.layout->FindBuiltLod(1) != nullptr);
    current = true;
    details.layout->SetAutoScreenSize(false);
    CHECK(!details.AutoScreenSize() && details.ScreenSize(1) == 0.375f && logs.Take() == 0u);
}

// 창에 붙은 보기는 다음 프레임에 다시 짓는다. 그 사이 옛 LOD 수 칸의 글은 모이지 않는다.
TEST(MeshDetailsStaged_OldCountBoxBeforeReread) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    MenuBench bench(scene.allocator, details.view);
    SharedPtr<ui::Element> cell = details.Cell(details.SettingsKey("NumberOfLODs"));
    ui::NumericEntryBox* count = FindNumber(cell.Get());
    REQUIRE(count != nullptr);
    REQUIRE(TypeNumber(*count, "3"));
    REQUIRE(details.layout->IsLodCountStaged());
    WarningCapture logs;
    REQUIRE(AddLods(scene, 1));
    CHECK(!details.layout->IsLodCountStaged() && logs.Take() == 1u);
    REQUIRE(TypeNumber(*count, "5"));
    CHECK(!details.layout->IsLodCountStaged());
    bench.Frame();
    CHECK(details.layout->ShownLodCount() == 2u && logs.Take() == 0u);
}

// 일부 섹션만 적힌 교환 LOD의 축소 설정을 고쳐도 그 섹션 값이 남고, 실행 취소가 표까지 되돌린다.
TEST(MeshDetailsStaged_KeepsBakedSections) {
    Scene scene;
    REQUIRE(scene.ready);
    const StringView fields[] = {"sourceLods", "sectionInfo"};
    bool added = true;
    REQUIRE(scene.EditBox(fields, [&](StaticMesh& mesh) noexcept {
        StaticMeshSourceLod lod(scene.allocator);
        lod.hasBakedSource = true;
        lod.bakedSource.polygonGroupCount = mesh.sourceLods[0].source.polygonGroupCount;
        added = mesh.sourceLods.TryPushBack(Move(lod)).IsOk();
        MeshSectionInfoEntry entry;
        entry.lod = 1;
        entry.info.castShadow = false;
        added = added && mesh.sectionInfo.TryPushBack(entry).IsOk();
    }) && added);
    Staged details(scene);
    REQUIRE(details.ready);
    const auto entries = [&]() noexcept {
        usize own = 0;
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            for (const MeshSectionInfoEntry& entry : mesh.sectionInfo) {
                own += entry.lod == 1 ? 1 : 0;
            }

            return true;
        }));
        return own;
    };
    REQUIRE(details.StagePercent(1, 0.5f));
    REQUIRE(details.layout->ApplyChanges(Scope::Lods));
    const auto* section = details.layout->FindSection(1, 0);
    REQUIRE(section != nullptr);
    CHECK(!section->info.castShadow && entries() == details.layout->SectionCount(0));
    REQUIRE(details.Undo());
    CHECK(entries() == 1u);
}

// 다시 짓기 전의 칸과 닫은 뒤의 칸은 모으지 못한다.
TEST(MeshDetailsStaged_LateCommits) {
    Scene scene;
    REQUIRE(scene.ready);
    Staged details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> percentCell = details.Cell(details.ReductionKey(0, "percentTriangles"));
    SharedPtr<ui::Element> countCell = details.Cell(details.SettingsKey("NumberOfLODs"));
    SharedPtr<ui::Element> choice = details.Cell(details.ReductionKey(0, "terminationCriterion"));
    ui::NumericEntryBox* percent = FindNumber(percentCell.Get());
    ui::NumericEntryBox* count = FindNumber(countCell.Get());
    REQUIRE(percent != nullptr && count != nullptr);
    REQUIRE(AddLods(scene, 1));
    details.view->FlushPending();
    REQUIRE(TypeNumber(*percent, "20"));
    REQUIRE(TypeNumber(*count, "5"));
    REQUIRE(Pick(AsCombo(choice), 1));
    CHECK(!details.layout->IsApplyNeeded());

    countCell = details.Cell(details.SettingsKey("NumberOfLODs"));
    percentCell = details.Cell(details.ReductionKey(0, "percentTriangles"));
    count = FindNumber(countCell.Get());
    percent = FindNumber(percentCell.Get());
    REQUIRE(percent != nullptr && count != nullptr);
    const uint64 revision = scene.boxDoc->Revision();
    details.layout->Release();
    CHECK(TypeNumber(*count, "5"));
    CHECK(TypeNumber(*percent, "20"));
    CHECK(!details.layout->ApplyChanges());
    CHECK(scene.boxDoc->Revision() == revision && details.LodsInMesh() == 2u);
}

} // namespace mesh_details_staged_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
