#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Curves/AnimationCurveNames.h"
#include "../Private/Timeline/AnimationTimelineRowCell.h"
#include "../Private/Timeline/AnimationTimelineRowList.h"
#include "AnimationCurveTestSupport.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <UiFramework/Controls/ComboButton.h>

// 커브의 명령과 메뉴의 시험이다(Docs/Design/AnimationComposition 13.16.9·13.16.11절).
namespace animation_curve_commands_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_curve_test_support;

constexpr usize SpeedRow = CurvesHeader + 1;
constexpr StringView AddRow = "Add Curve\xE2\x80\xA6";
constexpr StringView AddMetadataRow = "Add Metadata\xE2\x80\xA6";

TEST(EditorAnimation_CurveCommandsAdd) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveCommands& curves = bench.Commands();
    curves.Add("Blend", false);
    REQUIRE(bench.Refresh() && bench.HasCurves("Speed,Glow,Blend"));
    CHECK(!bench.Curves().Curve(2)->metadata && bench.Curves().Curve(2)->curve.Keys().IsEmpty());
    curves.Add("Tag", true);
    REQUIRE(bench.Refresh() && bench.HasCurves("Speed,Glow,Blend,Tag"));
    CHECK(bench.Curves().Curve(3)->metadata && bench.Steps() == bench.steps + 2);

    // 있는 이름과 빈 이름은 알리고 더하지 않는다.
    curves.Add("SPEED", false);
    CHECK(bench.notices == 1 && ShowsAs(bench.lastNotice, "Another curve already has this name."));
    curves.Add("", false);
    CHECK(bench.notices == 2 && bench.Steps() == bench.steps + 2);
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(bench.HasCurves("Speed,Glow"));
}

// 더하면 접어 둔 줄도 펴서 보인다. 다른 줄의 거르기에 걸려도 보인다.
TEST(EditorAnimation_CurveCommandsShowTheNewRow) {
    CurveBench bench;
    REQUIRE(bench.ready);
    bench.curveTracks.SetCollapsed(0, true);
    REQUIRE(bench.Refresh() && bench.curveTracks.LaneCount() == 1);
    bench.Commands().Add("Blend", false);
    REQUIRE(bench.Refresh());
    CHECK(bench.curveTracks.LaneCount() == 4);
}

// 이름의 목록에는 스켈레톤이 아는 이름 가운데 아직 없는 것이 있다.
TEST(EditorAnimation_CurveCommandsAddFromTheMenu) {
    CurveBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.assets.Change<Skeleton>(
        bench.assets.Asset(SkeletonId), [&](Skeleton& skeleton) noexcept {
            SkeletonCurveInfo smile(skeleton.curves.GetAllocator());
            smile.name = bench.assets.N("Smile");
            SkeletonCurveInfo glow(skeleton.curves.GetAllocator());
            glow.name = bench.assets.N("Glow");
            return skeleton.curves.TryPushBack(Move(smile)).IsOk() &&
                   skeleton.curves.TryPushBack(Move(glow)).IsOk();
        }));
    Array<String> names(bench.screen.allocator);
    REQUIRE(CollectNewCurveNames(bench.assets.Packages(), bench.curveEditing, names));
    REQUIRE(names.Size() == 1);
    CHECK(names[0].View() == "Smile");

    AnimationTimelineRowCell* const cell = bench.view->Rows()->FindCell(CurvesHeader);
    REQUIRE(cell != nullptr && cell->MenuButton() != nullptr);
    ui::ComboButton& button = *cell->MenuButton();
    REQUIRE(button.Open() && bench.screen.Paint());
    ui::MenuRow* const add = BlendWindowBench::FindRow(button.MenuContent(), AddRow);
    REQUIRE(add != nullptr && add->IsEnabled());
    CHECK(BlendWindowBench::FindRow(button.MenuContent(), AddMetadataRow) != nullptr);
    CHECK(BlendWindowBench::FindRow(button.MenuContent(), "Remove All Curves") != nullptr);
    CHECK(BlendWindowBench::FindRow(button.MenuContent(), "Show Curve Keys") != nullptr);
    REQUIRE(add->OpenSubMenuFocused(0) && bench.screen.Paint());
    auto* const picker = CommandsBench::Find<AnimationNamePicker>(bench.view->Parent());
    REQUIRE(picker != nullptr);
    // 처음에는 치지 않아 고른 것이 없다.
    picker->SetFilter("smile");
    CHECK(picker->RowCount() == 1 && picker->NameAt(0) == "Smile");
    picker->PickHighlighted();
    REQUIRE(bench.Refresh());
    // 줄의 단추로 연 메뉴도 모두 닫힌다.
    CHECK(!button.IsOpen() && bench.HasCurves("Speed,Glow,Smile"));
}

TEST(EditorAnimation_CurveCommandsConvert) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveCommands& curves = bench.Commands();
    // 메타데이터에서 커브로는 잃는 것이 없다.
    curves.SetMetadata(bench.Number(1), false);
    REQUIRE(bench.Refresh());
    CHECK(!bench.modals->isOpen && !bench.Curves().Curve(1)->metadata);
    CHECK(bench.Steps() == bench.steps + 1);
    // 키가 하나면 묻지 않는다.
    curves.SetMetadata(bench.Number(1), true);
    REQUIRE(bench.Refresh());
    CHECK(!bench.modals->isOpen && bench.Curves().Curve(1)->metadata);

    // 키가 둘 이상이면 묻는다.
    const usize steps = bench.Steps();
    curves.SetMetadata(bench.Number(0), true);
    REQUIRE(bench.modals->isOpen);
    CHECK(ShowsAs(bench.modals->title, "Animation Curves") && bench.Steps() == steps);
    REQUIRE(bench.Answer(1));
    CHECK(!bench.Curves().Curve(0)->metadata && bench.Steps() == steps);
    curves.SetMetadata(bench.Number(0), true);
    REQUIRE(bench.Answer(0));
    CHECK(bench.Curves().Curve(0)->metadata && bench.Curves().Curve(0)->curve.Keys().Size() == 1);
    CHECK(bench.Steps() == steps + 1);
}

TEST(EditorAnimation_CurveCommandsRemove) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveCommands& curves = bench.Commands();
    curves.Remove(bench.Number(1));
    REQUIRE(bench.Refresh());
    CHECK(!bench.modals->isOpen && bench.HasCurves("Speed"));
    REQUIRE(bench.Undo());

    // 시간을 늘이는 커브는 묻고, 지우면 그 이름도 비운다.
    const uint32 speed = bench.Number(0);
    curves.Remove(speed);
    REQUIRE(bench.modals->isOpen && bench.Answer(1));
    CHECK(bench.HasCurves("Speed,Glow"));
    curves.Remove(speed);
    REQUIRE(bench.Answer(0));
    CHECK(bench.HasCurves("Glow") &&
          bench.assets.Reads([](const AnimationComposition& composition) noexcept {
              return composition.timeStretchCurve.IsNone();
          }));
    // 없어진 번호는 아무 일도 하지 않는다.
    const usize steps = bench.Steps();
    curves.Remove(speed);
    curves.SetMetadata(speed, true);
    curves.Edit(speed);
    CHECK(!bench.modals->isOpen && bench.Steps() == steps && !bench.editedCurve);
}

TEST(EditorAnimation_CurveCommandsRemoveAll) {
    CurveBench bench;
    REQUIRE(bench.ready);
    AnimationCurveCommands& curves = bench.Commands();
    curves.RemoveAll();
    REQUIRE(bench.modals->isOpen && bench.Answer(1));
    CHECK(bench.HasCurves("Speed,Glow"));
    curves.RemoveAll();
    REQUIRE(bench.Answer(0));
    CHECK(bench.HasCurves("") && bench.Steps() == bench.steps + 1);
    // 지울 것이 없으면 묻지 않는다.
    curves.RemoveAll();
    CHECK(!bench.modals->isOpen);
    REQUIRE(bench.Undo());
    CHECK(bench.HasCurves("Speed,Glow"));

    // 창을 놓으면 답 없이 닫힌다.
    curves.RemoveAll();
    REQUIRE(bench.modals->isOpen);
    bench.CloseParts();
    CHECK(!bench.modals->isOpen && bench.HasCurves("Speed,Glow"));
}

// 커브 줄의 빈 곳은 그 커브의 메뉴고, 두 번 누르면 Curve Editor다.
TEST(EditorAnimation_CurveCommandsOnTheTrack) {
    CurveBench bench;
    REQUIRE(bench.ready && bench.OpenMenu(bench.At(0.5, SpeedRow, 0.5f)));
    CHECK(bench.IsOn("Rename") && bench.IsOn("Convert to Metadata") && bench.IsOn("Remove Curve"));
    CHECK(!bench.HasRow("New Slot") && !bench.HasRow("Convert to Curve"));
    REQUIRE(bench.Invoke("Edit Curve"));
    CHECK(bench.editedCurve == Optional<uint32>(bench.Number(0)));

    bench.editedCurve.Reset();
    const Vec2 at = bench.At(0.5, SpeedRow, 0.5f);
    REQUIRE(bench.screen.Click(at) &&
            bench.screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
            bench.screen.Send(ui::PointerEventType::Up, at));
    CHECK(bench.editedCurve == Optional<uint32>(bench.Number(0)));

    // 메타데이터에는 고칠 키가 없다.
    bench.editedCurve.Reset();
    bench.Commands().Edit(bench.Number(1));
    CHECK(!bench.editedCurve);
    bench.view->RevealLane(CurvesHeader + 2);
    REQUIRE(bench.Refresh() && bench.OpenMenu(bench.At(0.5, CurvesHeader + 2, 0.5f)));
    CHECK(!bench.HasRow("Edit Curve") && bench.IsOn("Convert to Curve") &&
          bench.IsOn("Remove Metadata"));
}

TEST(EditorAnimation_CurveCommandsReadOnly) {
    CurveBench bench;
    REQUIRE(bench.ready);
    // 다른 화면이 묶음을 열었으면 고칠 수 없다.
    REQUIRE(bench.assets.edits.BeginEdit());
    bench.Commands().Add("Blend", false);
    bench.Commands().RemoveAll();
    CHECK(bench.HasCurves("Speed,Glow"));
    bench.assets.edits.EndEdit(false);
    if (bench.modals->isOpen) {
        REQUIRE(bench.Answer(1));
    }

    // 놓은 뒤의 명령은 모두 꺼진다.
    const uint32 speed = bench.Number(0);
    const SharedPtr<AnimationCompositionCommands> kept = bench.commands;
    bench.CloseParts();
    kept->Curves()->Remove(speed);
    kept->Curves()->RemoveAll();
    kept->Curves()->Edit(speed);
    CHECK(!bench.modals->isOpen && !bench.editedCurve && bench.HasCurves("Speed,Glow"));
}

} // namespace animation_curve_commands_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
