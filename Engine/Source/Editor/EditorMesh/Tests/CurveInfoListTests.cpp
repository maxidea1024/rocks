#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveInfoTestSupport.h"

#include <TestSupport/Test.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextLabel.h>

// Anim Curves 탭의 화면 시험이다(Docs/Design/MeshEditor 17.11절 MX9g2 1–6).
namespace curve_info_list_tests_file {

using namespace curve_info_test;

namespace {

bool IsOn(const CurveInfoRow& row, CurveInfoFlag flag) noexcept {
    return row.FlagBox(flag)->GetState() == ui::CheckState::Checked;
}

} // namespace

// 행은 이름, 종류 둘, 연결 본의 수, Max LOD를 보인다.
TEST(CurveInfoList_ShowsRows) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.List().RootCount() == 4u);
    const CurveInfoRow* const smile = bench.Row("Smile");
    const CurveInfoRow* const speed = bench.Row("Speed");
    REQUIRE(smile != nullptr && speed != nullptr);
    CHECK(IsOn(*smile, CurveInfoFlag::MorphTarget) && !IsOn(*smile, CurveInfoFlag::Material) &&
          !IsOn(*speed, CurveInfoFlag::MorphTarget) && !IsOn(*speed, CurveInfoFlag::Material));
    CHECK(ShowsAs(smile->Bones()->BoundText(), "1") && ShowsAs(smile->MaxLod()->BoundText(), "2") &&
          ShowsAs(speed->Bones()->BoundText(), "0") &&
          ShowsAs(speed->MaxLod()->BoundText(), "255"));
    CHECK(TipShows(smile->FlagBox(CurveInfoFlag::MorphTarget), "MorphTarget") &&
          TipShows(smile->FlagBox(CurveInfoFlag::Material), "Material"));
}

// 표시는 누른 행만 바꾸고, 여럿을 골랐어도 다른 행은 그대로다.
TEST(CurveInfoList_TogglesFlags) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.ClickRow("Blink") &&
            bench.ClickRow("Speed", input::MouseButton::Left, input::Key::LeftShift));
    REQUIRE(bench.State().Selected().Size() == 4u);
    const usize records = bench.curves.Records();
    bench.Click(*bench.Row("Speed")->FlagBox(CurveInfoFlag::MorphTarget));
    CHECK(bench.Curve("Speed").info.isMorphTarget && !bench.Curve("Glow").info.isMorphTarget &&
          IsOn(*bench.Row("Speed"), CurveInfoFlag::MorphTarget) &&
          bench.curves.Records() == records + 1u);
    REQUIRE(bench.curves.assets.Undo());
    bench.Frames();
    CHECK(!IsOn(*bench.Row("Speed"), CurveInfoFlag::MorphTarget));
}

// 찾는 글과 종류를 함께 건다. 숨은 커브는 고른 채로 남지만 명령은 보이는 것만 다룬다.
TEST(CurveInfoList_Filters) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.ClickRow("Blink") &&
            bench.ClickRow("Glow", input::MouseButton::Left, input::Key::LeftControl));
    ui::MenuAnchor& filter = *bench.Panel().FilterButton();
    REQUIRE(filter.OpenFocused(SectionTestUser));
    bench.Frames();
    ui::MenuRow* const morph = CurveBench::Entry(filter, "Morph Target");
    REQUIRE(morph != nullptr);
    CHECK(TipShows(morph, "Show morph target curves") &&
          TipShows(CurveBench::Entry(filter, "Material"), "Show material curves"));
    morph->Invoke();
    filter.Close();
    bench.Frames();
    CHECK(bench.List().IsFlagFiltered(CurveInfoFlag::MorphTarget) &&
          bench.List().RootCount() == 2u && bench.Row("Glow") == nullptr &&
          PicksCurves(bench.State(), "Blink Glow"));
    REQUIRE(bench.List().SetSearchText("  LIN "));
    bench.Frames();
    CHECK(bench.List().RootCount() == 1u && bench.Row("Blink") != nullptr);

    const usize records = bench.curves.Records();
    bench.List().DeleteSelected();
    bench.Frames();
    CHECK(ListsCurves(bench.State(), "Glow Smile Speed") && PicksCurves(bench.State(), "Glow") &&
          bench.curves.Records() == records + 1u);
    CHECK(!bench.List().CanDeleteSelected() && !bench.List().CanCopySelected() &&
          !bench.List().CanRenameSelected());
    bench.List().ClearFlagFilters();
    REQUIRE(bench.List().SetSearchText(""));
    bench.Frames();
    CHECK(bench.List().RootCount() == 3u && bench.List().CanDeleteSelected() &&
          bench.List().List()->IsSelected(bench.Row("Glow")->Item().key));
}

// 단추는 이름 칸을 바로 치게 연다. 쓸 수 없으면 까닭을 보이고 열어 두고, 빈 글이면 그냥 닫는다.
TEST(CurveInfoList_AddsFromTheButton) {
    CurveBench bench;
    REQUIRE(bench.ready);
    ui::ActionButton& add = *bench.Panel().AddButton();
    CHECK(TipShows(&add, "Add a new curve metadata entry"));
    const usize records = bench.curves.Records();
    bench.Click(add);
    REQUIRE(add.IsOpen() && CurveBench::NewName(add) != nullptr);
    bench.Key(input::Key::Enter);
    CHECK(!add.IsOpen() && bench.curves.Records() == records);

    // 더한 커브가 걸러지면 거르기를 푼다.
    REQUIRE(bench.Panel().Search()->SetText("Smile") && bench.List().SetSearchText("Smile"));
    bench.List().SetFlagFilter(CurveInfoFlag::MorphTarget, true);
    bench.Frames();
    bench.Click(add);
    REQUIRE(add.IsOpen());
    bench.Type("blink");
    bench.Key(input::Key::Enter);
    CHECK(add.IsOpen() && bench.curves.Records() == records);
    bench.Type("ed");
    bench.Key(input::Key::Enter);
    CHECK(!add.IsOpen() && PicksCurves(bench.State(), "blinked") &&
          bench.curves.Records() == records + 1u);
    REQUIRE(bench.Row("blinked") != nullptr);
    CHECK(bench.List().SearchText().IsEmpty() &&
          !bench.List().IsFlagFiltered(CurveInfoFlag::MorphTarget) &&
          bench.List().List()->IsSelected(bench.Row("blinked")->Item().key));
}

// 문맥 메뉴는 고른 것이 없어도 열린다. 고르지 않은 행을 누르면 그것만 고른다.
TEST(CurveInfoList_ContextMenu) {
    CurveBench bench;
    REQUIRE(bench.ready);
    ui::MenuAnchor& menu = *bench.List().ContextMenu();
    const ui::Geometry& area = bench.List().GetGeometry();
    bench.ClickAt(area.render.Apply(area.size - Vec2{40.0f, 40.0f}), input::MouseButton::Right);
    REQUIRE(menu.IsOpen());
    for (const StringView off : {StringView("Rename Curve"), StringView("Delete Curve"),
                                 StringView("Copy"), StringView("Paste")}) {
        const ui::MenuRow* const row = CurveBench::Entry(menu, off);
        CHECK(row != nullptr && !row->IsEnabled());
    }

    // 메뉴의 Add Curve는 같은 자리에 이름 칸을 연다.
    REQUIRE(bench.Choose(menu, "Add Curve"));
    ui::MenuAnchor& add = *bench.List().AddMenu();
    REQUIRE(add.IsOpen() && CurveBench::NewName(add) != nullptr);
    bench.Type("Frown");
    bench.Key(input::Key::Enter);
    CHECK(!add.IsOpen() && PicksCurves(bench.State(), "Frown"));

    REQUIRE(bench.ClickRow("Smile", input::MouseButton::Right));
    CHECK(menu.IsOpen() && PicksCurves(bench.State(), "Smile"));
    REQUIRE(bench.Choose(menu, "Copy"));
    REQUIRE(bench.ClickRow("Smile", input::MouseButton::Right) &&
            bench.Choose(menu, "Delete Curve") && bench.Row("Smile") == nullptr);
    REQUIRE(bench.ClickRow("Blink", input::MouseButton::Right) && bench.Choose(menu, "Paste"));
    CHECK(bench.Row("Smile") != nullptr && PicksCurves(bench.State(), "Smile"));
}

// F2로 이름을 고친다. 쓸 수 없는 이름은 확정되지 않고, 고치는 동안의 Delete는 글의 것이다.
TEST(CurveInfoList_RenamesInPlace) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.ClickRow("Smile"));
    const usize records = bench.curves.Records();
    bench.Key(input::Key::F2);
    REQUIRE(bench.Row("Smile")->Editor()->IsInEditMode());
    bench.Key(input::Key::Delete);
    CHECK(bench.Row("Smile") != nullptr && bench.curves.Records() == records);
    bench.Type("Beam");
    bench.Key(input::Key::Enter);
    CHECK(ListsCurves(bench.State(), "Beam Blink Glow Speed") &&
          PicksCurves(bench.State(), "Beam") && bench.curves.Records() == records + 1u);

    bench.Key(input::Key::F2);
    REQUIRE(bench.Row("Beam")->Editor()->IsInEditMode());
    bench.Key(input::Key::A, input::Key::LeftControl);
    bench.Type("Glow");
    bench.Key(input::Key::Enter);
    CHECK(bench.curves.Records() == records + 1u && bench.curves.window.notices == 0u);
    bench.Key(input::Key::Escape);
    CHECK(!bench.Row("Beam")->Editor()->IsInEditMode() &&
          ListsCurves(bench.State(), "Beam Blink Glow Speed"));
}

// Delete, Ctrl+C, Ctrl+V다. 놓은 뒤에는 남은 요소가 마지막 모습으로 그려진다.
TEST(CurveInfoList_Keys) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.ClickRow("Blink") &&
            bench.ClickRow("Speed", input::MouseButton::Left, input::Key::LeftControl));
    bench.Key(input::Key::C, input::Key::LeftControl);
    bench.Key(input::Key::Delete);
    CHECK(ListsCurves(bench.State(), "Glow Smile") && bench.State().Selected().IsEmpty());
    bench.Key(input::Key::V, input::Key::LeftControl);
    CHECK(ListsCurves(bench.State(), "Blink Glow Smile Speed") &&
          PicksCurves(bench.State(), "Blink Speed"));

    const auto content = bench.tools.Tab()->Content();
    REQUIRE(content);
    const SharedPtr<CurveInfoState> state = bench.tools.State();
    bench.skeleton.Release();
    bench.tools.Release();
    REQUIRE(bench.curves.assets.Undo());
    bench.Frames();
    CHECK(ListsCurves(*state, "Blink Glow Smile Speed"));
}

// 고칠 수 없는 창에서는 더하기 단추, 표시, 이름이 꺼진다.
TEST(CurveInfoList_ReadOnly) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.ClickRow("Smile"));
    bench.curves.assets.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.List().CanRenameSelected() && !bench.List().CanDeleteSelected() &&
          bench.List().CanCopySelected());
    // 표시는 다시 그릴 때 꺼진다.
    REQUIRE(bench.List().SetSearchText("Smile"));
    bench.Frames();
    CHECK(!bench.Panel().AddButton()->IsEnabled() &&
          !bench.Row("Smile")->FlagBox(CurveInfoFlag::Material)->IsEnabled());
    bench.curves.assets.scene.bodyDoc->SetReadOnly(false);
}

} // namespace curve_info_list_tests_file

#endif
