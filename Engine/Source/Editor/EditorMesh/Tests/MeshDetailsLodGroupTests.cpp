#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsLodGroupTestSupport.h"

#include <Base/InitializerList.h>

// 정적 메시 LOD Group 콤보의 시험이다(Docs/Design/MeshAnimationAssets 5.8.4절): 항목, 물음, 실행
// 취소, None, 거절. LOD Import의 물음은 MeshLodImportFlowTests.cpp에 있다.
namespace mesh_details_lod_group_tests_file {

using namespace mesh_details_test;

namespace {

constexpr StringView LightMapFields[] = {"lightMapResolution", "autoComputeLodScreenSize"};
constexpr int32 AuthoredLightMap = 32;

// LOD Group 칸이다. 콤보는 칸이 쥔다.
struct GroupCell {
    explicit GroupCell(Builds& details) noexcept
        : cell(details.Cell(details.SettingsKey("LODGroup"))),
          combo(FindPart<ui::TextComboBox>(cell.Get(),
                                           [](const ui::TextComboBox&) noexcept { return true; })) {
    }

    SharedPtr<ui::Element> cell;
    ui::TextComboBox* combo = nullptr;
};

bool HasGroup(Scene& scene, StringView name) noexcept {
    const Name expected = scene.Intern(name);
    return scene.ReadBox(
        [&](const StaticMesh& mesh) noexcept { return mesh.lodGroup == expected; });
}

} // namespace

// 항목은 None과 이름 차례의 그룹이다. 테이블에 없는 이름도 메시가 쓰는 동안 보이고, 프로파일은 한
// 번만 읽는다.
TEST(MeshDetailsLodGroup_Options) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    LodGroupQuestion question(details);
    GroupCell shown(details);
    REQUIRE(shown.combo != nullptr);
    REQUIRE(shown.combo->OptionCount() == 3u);
    CHECK(shown.combo->OptionAt(0).IsEmpty());
    CHECK(shown.combo->OptionAt(1) == StringView("Crowd"));
    CHECK(shown.combo->OptionAt(2) == StringView("SmallProp"));
    CHECK(shown.combo->SelectedIndex() == 0);
    CHECK(FindText(shown.cell.Get(), "None") != nullptr);

    REQUIRE(SetGroupName(scene, "Ghost"));
    details.view->FlushPending();
    REQUIRE(shown.combo->OptionCount() == 4u);
    CHECK(shown.combo->OptionAt(2) == StringView("Ghost"));
    CHECK(shown.combo->SelectedText() == StringView("Ghost"));
    REQUIRE(SetGroupName(scene, "Crowd"));
    details.view->FlushPending();
    CHECK(shown.combo->OptionCount() == 3u);
    CHECK(shown.combo->SelectedText() == StringView("Crowd"));
    CHECK(question.asked == 0u);
    CHECK(question.reads == 1u);
}

// 그룹을 고르면 묻는다. No면 콤보가 돌아오고 모은 값이 남는다. Yes면 기본값이 LOD 설정을 덮고 모은
// 값은 Warning 없이 버려진다. 실행 취소 한 번에 모두 돌아온다.
TEST(MeshDetailsLodGroup_ChooseAndUndo) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditBox(LightMapFields, [](StaticMesh& mesh) noexcept {
        mesh.lightMapResolution = AuthoredLightMap;
        mesh.autoComputeLodScreenSize = false;
    }));
    Builds details(scene, true, true);
    REQUIRE(details.ready);
    LodGroupQuestion question(details);
    GroupCell shown(details);
    REQUIRE(shown.combo != nullptr);
    REQUIRE(details.StageNormals(0));
    WarningCapture logs;
    REQUIRE(shown.combo->Select(2, ui::SelectionCause::Pointer));
    REQUIRE(question.asked == 1u);
    CHECK(ShowsAs(question.shown,
                  "Changing LOD group will overwrite the current settings with the defaults from "
                  "LOD group 'SmallProp'. Do you wish to continue?"));
    question.Answer(false);
    CHECK(shown.combo->SelectedIndex() == 0);
    CHECK(HasGroup(scene, ""));
    CHECK(details.layout->IsApplyNeeded());

    REQUIRE(shown.combo->Select(2, ui::SelectionCause::Pointer));
    REQUIRE(question.asked == 2u);
    question.Answer(true);
    CHECK(!details.layout->IsApplyNeeded());
    CHECK(logs.Take() == 0u);
    CHECK(HasGroup(scene, "SmallProp"));
    CHECK(scene.boxDoc->History().NextUndoTitle() == StringView("Set LOD Group"));
    const auto usesDefaults = [&]() noexcept {
        return scene.ReadBox([](const StaticMesh& mesh) noexcept {
            return mesh.sourceLods.Size() == SmallPropLods &&
                   mesh.sourceLods[1].reduction.percentTriangles == SmallPropPercent &&
                   mesh.lightMapResolution == SmallPropLightMap && mesh.autoComputeLodScreenSize;
        });
    };
    CHECK(usesDefaults());
    details.view->FlushPending();
    CHECK(details.layout->LodCount() == SmallPropLods);
    CHECK(GroupCell(details).combo->SelectedText() == StringView("SmallProp"));

    REQUIRE(details.Undo());
    CHECK(HasGroup(scene, ""));
    CHECK(scene.ReadBox([](const StaticMesh& mesh) noexcept {
        return mesh.sourceLods.Size() == 1 && mesh.lightMapResolution == AuthoredLightMap &&
               !mesh.autoComputeLodScreenSize;
    }));
    REQUIRE(details.Redo());
    CHECK(HasGroup(scene, "SmallProp") && usesDefaults());
}

// None은 묻지 않고 이름만 지운다. LOD와 모은 값은 그대로다.
TEST(MeshDetailsLodGroup_None) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(AddLods(scene, 1));
    REQUIRE(SetGroupName(scene, "SmallProp"));
    Builds details(scene, true, true);
    REQUIRE(details.ready);
    LodGroupQuestion question(details);
    GroupCell shown(details);
    REQUIRE(shown.combo != nullptr);
    CHECK(shown.combo->SelectedText() == StringView("SmallProp"));
    REQUIRE(details.StageNormals(0));
    REQUIRE(shown.combo->Select(0, ui::SelectionCause::Pointer));
    CHECK(question.asked == 0u);
    CHECK(HasGroup(scene, ""));
    CHECK(details.layout->LodCount() == 2u);
    CHECK(details.layout->IsApplyNeeded());
    REQUIRE(details.Undo());
    CHECK(HasGroup(scene, "SmallProp"));
    CHECK(shown.combo->SelectedText() == StringView("SmallProp"));
}

// 없는 이름과 읽기 전용은 묻지 않는다. 묻는 동안 메시가 바뀌었으면 Yes여도 그대로이고, 닫은 뒤의
// 답은 아무 일도 하지 않는다.
TEST(MeshDetailsLodGroup_Rejects) {
    Scene scene;
    REQUIRE(scene.ready);
    Builds details(scene);
    REQUIRE(details.ready);
    LodGroupQuestion question(details);
    GroupCell shown(details);
    REQUIRE(shown.combo != nullptr);
    WarningCapture logs;
    details.layout->ChooseLodGroup("Ghost");
    CHECK(question.asked == 0u && logs.Take() == 1u);
    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.RowEnabled(details.SettingsKey("LODGroup")));
    details.layout->ChooseLodGroup("Crowd");
    scene.boxDoc->SetReadOnly(false);
    CHECK(question.asked == 0u && logs.Take() == 1u);
    // 읽기 전용이어도 밖에서 바뀐 그룹은 알림 없이 따라간다.
    REQUIRE(SetGroupName(scene, "SmallProp"));
    scene.boxDoc->SetReadOnly(true);
    details.view->FlushPending();
    CHECK(shown.combo->SelectedText() == StringView("SmallProp"));
    scene.boxDoc->SetReadOnly(false);
    REQUIRE(SetGroupName(scene, ""));
    details.view->FlushPending();
    CHECK(shown.combo->SelectedIndex() == 0);
    CHECK(question.asked == 0u && logs.Take() == 0u);

    REQUIRE(shown.combo->Select(1, ui::SelectionCause::Pointer));
    REQUIRE(question.asked == 1u);
    details.layout->AddSlot();
    question.Answer(true);
    CHECK(HasGroup(scene, "") && logs.Take() == 1u);
    CHECK(shown.combo->SelectedIndex() == 0);

    details.layout->ChooseLodGroup("Crowd");
    REQUIRE(question.asked == 2u);
    details.layout->Release();
    question.Answer(true);
    CHECK(HasGroup(scene, "") && logs.Take() == 0u);
}

// 프로파일을 읽지 못하면 None과 지금 그룹만 있고, 읽기를 되풀이하지 않는다.
TEST(MeshDetailsLodGroup_NoProfile) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(SetGroupName(scene, "Crowd"));
    Builds details(scene);
    REQUIRE(details.ready);
    LodGroupQuestion question(details);
    question.fails = true;
    WarningCapture logs;
    GroupCell shown(details);
    REQUIRE(shown.combo != nullptr);
    CHECK(shown.combo->OptionCount() == 2u);
    CHECK(shown.combo->SelectedText() == StringView("Crowd"));
    CHECK(logs.Take() == 1u);
    GroupCell again(details);
    REQUIRE(again.combo != nullptr);
    CHECK(question.reads == 1u && logs.Take() == 0u);
    REQUIRE(again.combo->Select(0, ui::SelectionCause::Pointer));
    CHECK(HasGroup(scene, ""));
}

} // namespace mesh_details_lod_group_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
