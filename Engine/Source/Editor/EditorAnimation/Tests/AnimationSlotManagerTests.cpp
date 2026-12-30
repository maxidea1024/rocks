#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Slots/AnimationSlotDragOperation.h"
#include "AnimationSlotManagerTestBench.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetKindDesc.h>
#include <ToolElements/Dialogs/AppReturnType.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Text/TextLabel.h>

// Slot Manager 탭의 시험이다(Docs/Design/AnimationComposition 13.17.6–13.17.8절).
namespace animation_slot_manager_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_slot_manager_test_support;
using Reason = AnimationSlotUseReason;

// 쓰는 에셋이 있으면 이름을 바꾸지 않고 목록을 연다. 에셋을 고치고 저장한 뒤 Retry로 끝낸다.
TEST(EditorAnimation_SlotManagerBlocksARename) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.HookQuestions();
    REQUIRE(bench.Pick("UpperBody") && bench.FocusTree() && bench.Press(input::Key::F2));
    REQUIRE(bench.NamePopup() != nullptr && bench.Type("Arms"));
    const usize steps = bench.Steps();
    CHECK(bench.NamePopup() == nullptr && bench.IsIn("Arms", {}) &&
          bench.IsIn("UpperBody", "DefaultGroup"));
    REQUIRE(bench.Uses().IsShown() && bench.Uses().Rows().Size() == 1);
    CHECK(ShowsAs(bench.Uses().Rows()[0].name, "Attack") &&
          bench.Uses().Rows()[0].reason == Reason::Content);
    CHECK(!bench.Uses().SaveButton()->IsEnabled() && bench.questions == 0);

    // 그대로면 Retry도 막힌다.
    REQUIRE(bench.Press(bench.Uses().RetryButton()) && bench.Frame());
    CHECK(bench.Uses().IsShown() && bench.IsIn("Arms", {}));

    // 이제 저장된 파일만 쓴다. 저장하면 목록이 비고, 그래도 스스로 고치지는 않는다.
    bench.AllowSaving();
    REQUIRE(bench.UseSlot(1, "DefaultSlot") && bench.Press(bench.Uses().RetryButton()));
    REQUIRE(bench.Frame() && bench.Uses().Rows().Size() == 1);
    CHECK(bench.Uses().Rows()[0].reason == Reason::SavedFile);
    REQUIRE(bench.Press(bench.Uses().SaveButton()) && bench.Frame());
    CHECK(bench.window.saves == 1 && bench.window.saved == FixedId(CompositionId));
    CHECK(bench.Uses().IsShown() && bench.Uses().Rows().IsEmpty() && bench.IsIn("Arms", {}));

    REQUIRE(bench.Press(bench.Uses().RetryButton()) && bench.Frame());
    CHECK(!bench.Uses().IsShown() && bench.IsIn("Arms", "DefaultGroup") &&
          bench.IsIn("UpperBody", {}));
    CHECK(bench.IsPicked("Arms") && bench.Steps() == steps + 1 && bench.window.notices == 0);
}

// 안내대로 새 이름의 슬롯을 먼저 더하고 에셋을 고친 뒤 Retry를 누르면 옛 슬롯만 지운다.
TEST(EditorAnimation_SlotManagerRetriesAfterAddingTheNewSlot) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.HookQuestions();
    REQUIRE(bench.Pick("UpperBody"));
    bench.panel->AskRename();
    REQUIRE(bench.Type("Arms") && bench.Uses().IsShown());
    bench.panel->AskNewSlot();
    REQUIRE(bench.Type("Arms") && bench.IsIn("Arms", "DefaultGroup"));

    // 아직 쓰고 있으면 이름이 겹친다고 알리지 않고 목록을 새로 한다.
    REQUIRE(bench.Press(bench.Uses().RetryButton()) && bench.Frame());
    CHECK(bench.Uses().IsShown() && bench.Uses().Rows()[0].reason == Reason::Content &&
          bench.window.notices == 0);
    bench.AllowSaving();
    REQUIRE(bench.UseSlot(1, "Arms") && bench.Press(bench.Uses().RetryButton()) && bench.Frame());
    REQUIRE(bench.Uses().Rows().Size() == 1);
    CHECK(bench.Uses().Rows()[0].reason == Reason::SavedFile);
    REQUIRE(bench.Press(bench.Uses().SaveButton()) && bench.Frame());
    REQUIRE(bench.Uses().IsShown() && bench.Uses().Rows().IsEmpty());

    const usize steps = bench.Steps();
    REQUIRE(bench.Press(bench.Uses().RetryButton()) && bench.Frame());
    CHECK(!bench.Uses().IsShown() && bench.IsIn("UpperBody", {}) &&
          bench.IsIn("Arms", "DefaultGroup") && bench.IsPicked("Arms"));
    CHECK(bench.Steps() == steps + 1 && bench.window.notices == 0 && bench.questions == 0);
}

// 밖에서 슬롯이 없어진 뒤 프레임보다 먼저 편집해도 알리고, 그 편집을 밖의 것으로 세지 않는다.
TEST(EditorAnimation_SlotManagerTellsBeforeItsOwnEdit) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    const auto popSlot = [&]() noexcept {
        return bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                             [&](Skeleton& skeleton) noexcept {
                                                 (void)skeleton.slotGroups[0].slots.TryPopBack();
                                                 return true;
                                             });
    };
    REQUIRE(popSlot());
    bench.panel->AskNewGroup();
    CHECK(bench.window.notices == 1);
    REQUIRE(bench.Type("Legs") && bench.IsPicked("Legs", true));
    CHECK(bench.window.notices == 1);
}

// 메뉴를 연 뒤 그룹의 차례가 바뀌어도 고른 이름의 그룹으로 옮긴다. 없어졌으면 옮기지 않는다.
TEST(EditorAnimation_SlotManagerMovesToTheNamedGroup) {
    SlotManagerBench bench;
    REQUIRE(bench.ready && bench.Pick("DefaultSlot"));
    bench.panel->AskNewGroup();
    REQUIRE(bench.Type("Legs") && bench.Pick("Face"));
    const Name legs = bench.assets.N("Legs");
    // Legs는 셋째였는데 둘째 자리의 번호로 눌렀다.
    bench.panel->MoveSelected(1, legs);
    REQUIRE(bench.Frame());
    CHECK(bench.IsIn("Face", "Legs") && bench.window.notices == 0);
    bench.panel->MoveSelected(0, bench.assets.N("Gone"));
    CHECK(bench.IsIn("Face", "Legs") && bench.window.notices == 1);
}

// 목록은 다른 편집을 해도 남고, 막힌 슬롯이 없어지면 닫힌다. 줄을 두 번 누르면 에셋을 연다.
TEST(EditorAnimation_SlotManagerKeepsTheUseList) {
    SlotManagerBench bench;
    AssetId opened{};
    bool canOpen = true;
    auto kind = bench.kinds.Register(
        {.type = ObjectTypeIdOf<AnimationComposition>(),
         .displayName = Text::FromValue("Composition"),
         .open = AssetOpener::CreateLambda([&](AssetId asset) noexcept {
             opened = asset;
             return canOpen ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
         })});
    REQUIRE(bench.ready && kind);
    REQUIRE(bench.Pick("UpperBody"));
    bench.panel->RemoveSelected();
    REQUIRE(bench.Frame() && bench.Uses().IsShown() && bench.Uses().Rows().Size() == 1);
    CHECK(ShowsAs(bench.Uses().Rows()[0].kind, "Composition"));
    // 저장할 수 없는 창이면 Save Listed도 꺼진다.
    CHECK(!bench.Uses().SaveButton()->IsEnabled() && !bench.panel->CanSave());

    const ui::Geometry& row = bench.Uses().List()->ChildAt(0)->GetGeometry();
    const Vec2 at = row.render.Apply(row.size * 0.5f);
    REQUIRE(bench.screen.Click(at) &&
            bench.screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
            bench.screen.Up(at));
    CHECK(opened == FixedId(CompositionId) && bench.window.notices == 0);
    canOpen = false;
    REQUIRE(bench.screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
            bench.screen.Up(at));
    // 여는 쪽이 알리므로 창은 알리지 않는다. 여는 것이 없으면 창이 알린다.
    CHECK(bench.window.notices == 0);
    kind.Value() = {};
    REQUIRE(bench.screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
            bench.screen.Up(at));
    CHECK(bench.window.notices == 1 && bench.window.state == ui::NotificationCompletionState::Fail);

    // 새 슬롯을 더해도 남는다.
    REQUIRE(bench.Pick("DefaultGroup", true));
    bench.panel->AskNewSlot();
    REQUIRE(bench.Type("Arms") && bench.IsIn("Arms", "DefaultGroup"));
    CHECK(bench.Uses().IsShown());
    REQUIRE(bench.Press(bench.Uses().CloseButton()) && bench.Frame());
    CHECK(!bench.Uses().IsShown() && bench.IsIn("UpperBody", "DefaultGroup"));

    REQUIRE(bench.Pick("UpperBody"));
    bench.panel->RemoveSelected();
    REQUIRE(bench.Frame() && bench.Uses().IsShown());
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [&](Skeleton& skeleton) noexcept {
                                              skeleton.slotGroups[0].slots.Clear();
                                              return true;
                                          }) &&
            bench.Frame());
    CHECK(!bench.Uses().IsShown());
}

// 새 이름은 슬롯과 그룹을 통틀어 겹칠 수 없다. 겹치면 까닭을 보이고 칸이 열린 채다. 더한 것은
// 찾기에 가려져 있어도 고르고 보이게 한다.
TEST(EditorAnimation_SlotManagerAddsAndFinds) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Tree().Rows().Size() == 5);
    REQUIRE(bench.Pick("Face"));
    const usize steps = bench.Steps();
    bench.panel->AskNewSlot();
    REQUIRE(bench.NamePopup() != nullptr && bench.Type("upperBODY"));
    REQUIRE(bench.NamePopup() != nullptr);
    CHECK(!bench.NamePopup()->ErrorText().IsEmpty() && bench.Steps() == steps);
    REQUIRE(bench.Type("facegroup"));
    REQUIRE(bench.NamePopup() != nullptr);
    REQUIRE(bench.Type("Brow"));
    CHECK(bench.NamePopup() == nullptr && bench.IsIn("Brow", "FaceGroup") &&
          bench.IsPicked("Brow") && bench.Steps() == steps + 1);

    REQUIRE(bench.panel->Search()->SetText("face") && bench.Tree().SetFilter("face") &&
            bench.screen.Paint());
    // 그룹의 이름이 맞으면 그 슬롯을 모두 보인다.
    CHECK(bench.Tree().Rows().Size() == 3 && bench.IsPicked("Brow"));
    bench.panel->AskNewGroup();
    REQUIRE(bench.Type("Legs"));
    CHECK(!bench.Tree().IsFiltered() && bench.panel->Search()->GetText().IsEmpty());
    CHECK(bench.IsPicked("Legs", true) && bench.Tree().Rows().Size() == 7);

    // 없는 슬롯 때문에 찾기를 지우지 않는다.
    REQUIRE(bench.Tree().SetFilter("legs") && bench.Tree().Rows().Size() == 1);
    bench.panel->SelectSlot(bench.assets.N("Nothing"));
    CHECK(bench.Tree().IsFiltered());
    bench.panel->SelectSlot(bench.assets.N("UpperBody"));
    CHECK(!bench.Tree().IsFiltered() && bench.IsPicked("UpperBody"));

    REQUIRE(bench.assets.History().Undo() && bench.Frame());
    CHECK(bench.Tree().Rows().Size() == 6);
}

// 컴포지션의 슬롯을 가르는 옮기기만 묻는다. 다시 모으는 것은 묻지 않는다.
TEST(EditorAnimation_SlotManagerAsksBeforeSplitting) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.HookQuestions();
    const usize steps = bench.Steps();
    REQUIRE(bench.Pick("UpperBody"));
    bench.MoveTo(1);
    // 메뉴가 닫힌 다음 프레임에 묻는다. 묻는 동안에는 다른 편집을 받지 않는다.
    CHECK(bench.questions == 0 && bench.panel->NeedsUpdate() && !bench.panel->CanEdit());
    REQUIRE(bench.Frame() && bench.questions == 1);
    CHECK(bench.Asks("Attack") && bench.Asks("UpperBody") && bench.Asks("FaceGroup"));
    CHECK(!bench.panel->NeedsUpdate() && !bench.panel->CanEdit() && !bench.panel->CanRemove());
    REQUIRE(bench.Answer(ui::AppReturnType::No));
    CHECK(bench.IsIn("UpperBody", "DefaultGroup") && bench.Steps() == steps &&
          bench.panel->CanEdit());

    bench.MoveTo(1);
    REQUIRE(bench.Frame() && bench.questions == 2 && bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.IsIn("UpperBody", "FaceGroup") && bench.Steps() == steps + 1 &&
          bench.IsPicked("UpperBody"));

    REQUIRE(bench.Pick("DefaultSlot"));
    bench.MoveTo(1);
    REQUIRE(bench.Frame());
    CHECK(bench.questions == 2 && bench.IsIn("DefaultSlot", "FaceGroup") &&
          bench.Steps() == steps + 2);
}

// 답하는 동안 결과가 달라졌으면 새 결과로 다시 묻는다. 스켈레톤을 바꾸면 물음을 버린다.
TEST(EditorAnimation_SlotManagerChecksAgainAfterTheAnswer) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.HookQuestions();
    REQUIRE(bench.Pick("UpperBody"));
    bench.MoveTo(1);
    REQUIRE(bench.Frame() && bench.questions == 1 && !bench.Asks("Kick"));
    const StringView both[] = {"DefaultSlot", "UpperBody"};
    REQUIRE(bench.assets.MakeComposition("/Game/Kick", ExtraId, SkeletonId,
                                         Span<const StringView>(both)));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.questions == 2 && bench.Asks("Kick") && bench.IsIn("UpperBody", "DefaultGroup"));

    // 답할 때 슬롯이 이미 없으면 하지 않고 까닭을 알린다.
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [&](Skeleton& skeleton) noexcept {
                                              (void)skeleton.slotGroups[0].slots.TryPopBack();
                                              return true;
                                          }));
    REQUIRE(bench.Answer(ui::AppReturnType::Yes));
    CHECK(bench.questions == 2 && bench.IsIn("UpperBody", {}) && bench.window.notices >= 1);

    SlotManagerBench other;
    REQUIRE(other.ready);
    other.HookQuestions();
    REQUIRE(other.Pick("UpperBody"));
    other.MoveTo(1);
    REQUIRE(other.Frame() && other.questions == 1);
    const usize steps = other.Steps();
    other.panel->SetSkeleton(other.assets.Asset(OtherSkeletonId));
    REQUIRE(other.Answer(ui::AppReturnType::Yes));
    CHECK(other.Steps() == steps && other.panel->CanEdit());
    // 스켈레톤이 없으면 까닭만 보인다.
    CHECK(other.panel->Hint()->GetVisibility() == ui::Visibility::Collapsed);
    other.panel->SetSkeleton({});
    REQUIRE(other.Frame());
    CHECK(other.panel->Hint()->GetVisibility() == ui::Visibility::Visible &&
          other.Tree().GetVisibility() == ui::Visibility::Collapsed && !other.panel->CanEdit());
}

// 시험의 갈고리가 없으면 셸의 대화상자로 묻고, 놓으면 답 없이 닫는다.
TEST(EditorAnimation_SlotManagerOpensADialog) {
    SlotManagerBench bench;
    REQUIRE(bench.ready && bench.Pick("UpperBody"));
    const usize steps = bench.Steps();
    bench.MoveTo(1);
    REQUIRE(bench.Frame() && bench.modals->isOpen);
    CHECK(ShowsAs(bench.modals->title, "Change Slots"));
    bench.panel->Stop();
    CHECK(!bench.modals->isOpen && bench.Steps() == steps && !bench.panel->CanEdit());
    // 놓은 뒤에는 아무 일도 하지 않는다.
    bench.panel->AskNewSlot();
    bench.panel->Save();
    CHECK(bench.Frame() && bench.window.saves == 0);
}

// 이름 칸이 열린 동안 스켈레톤이 바뀌면 지금 것에 다시 해 본다.
TEST(EditorAnimation_SlotManagerNameBoxFollowsChanges) {
    SlotManagerBench bench;
    REQUIRE(bench.ready && bench.Pick("Face") && bench.FocusTree());
    REQUIRE(bench.Press(input::Key::F2) && bench.NamePopup() != nullptr);
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [&](Skeleton& skeleton) noexcept {
                                              skeleton.slotGroups[1].slots.Clear();
                                              return true;
                                          }));
    REQUIRE(bench.Type("Head"));
    REQUIRE(bench.NamePopup() != nullptr);
    CHECK(ShowsAs(bench.NamePopup()->ErrorText(), "The slot or slot group no longer exists"));
    CHECK(bench.IsIn("Head", {}));

    bench.panel->SetSkeleton(bench.assets.Asset(OtherSkeletonId));
    REQUIRE(bench.Frame());
    CHECK(bench.NamePopup() == nullptr);

    // 그대로 두고 Enter를 누르면 닫기만 한다.
    SlotManagerBench same;
    REQUIRE(same.ready && same.Pick("UpperBody") && same.FocusTree());
    const usize steps = same.Steps();
    REQUIRE(same.Press(input::Key::F2) && same.Type("UpperBody"));
    CHECK(same.NamePopup() == nullptr && !same.Uses().IsShown() && same.Steps() == steps);
}

// 실행 취소로 쓰이는 슬롯이 없어지면 알린다. 막지는 않는다.
TEST(EditorAnimation_SlotManagerTellsAboutLostSlots) {
    SlotManagerBench bench;
    REQUIRE(bench.ready && bench.Pick("DefaultGroup", true));
    bench.panel->AskNewSlot();
    REQUIRE(bench.Type("Legs") && bench.IsIn("Legs", "DefaultGroup"));
    REQUIRE(bench.UseSlot(1, "Legs") && bench.Frame());
    CHECK(bench.window.notices == 0);

    REQUIRE(bench.assets.History().Undo() && bench.Frame());
    CHECK(bench.IsIn("Legs", {}) && bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "Slots that are still in use were removed"));
    REQUIRE(bench.Frame() && bench.window.notices == 1);
    REQUIRE(bench.assets.History().Redo() && bench.Frame());
    CHECK(bench.IsIn("Legs", "DefaultGroup") && bench.window.notices == 1);
}

// 기본 이름은 지우거나 바꿀 수 없다. 쓸 수 없는 스켈레톤이면 보이기만 한다.
TEST(EditorAnimation_SlotManagerProtectsSlots) {
    SlotManagerBench bench;
    REQUIRE(bench.ready && bench.FocusTree());
    const ui::CommandList& commands = *bench.panel->Commands();
    REQUIRE(bench.Pick("DefaultSlot"));
    CHECK(!commands.IsEnabled(GenericRenameCommand) && !commands.IsEnabled(GenericDeleteCommand));
    REQUIRE(bench.Pick("DefaultGroup", true));
    CHECK(!commands.IsEnabled(GenericDeleteCommand));
    REQUIRE(bench.Pick("FaceGroup", true));
    CHECK(!commands.IsEnabled(GenericRenameCommand) && commands.IsEnabled(GenericDeleteCommand));
    // 찾기 칸의 Delete는 슬롯을 지우지 않는다.
    REQUIRE(bench.screen.app.SetFocus(0, *bench.panel->Search()));
    REQUIRE(bench.Press(input::Key::Delete));
    CHECK(bench.IsIn("Face", "FaceGroup"));
    REQUIRE(bench.FocusTree() && bench.Press(input::Key::Delete));
    CHECK(bench.IsIn("Face", {}) && bench.Tree().Rows().Size() == 3 &&
          bench.Tree().Selected() == nullptr);

    REQUIRE(bench.assets.Packages().MarkWriteProtected(FixedId(SkeletonId)));
    REQUIRE(bench.Pick("UpperBody"));
    CHECK(!bench.panel->CanEdit() && !commands.IsEnabled(GenericRenameCommand) &&
          !commands.IsEnabled(GenericDeleteCommand));
    const usize steps = bench.Steps();
    bench.panel->AskNewGroup();
    bench.MoveTo(0);
    REQUIRE(bench.Press(input::Key::F2) && bench.Press(input::Key::Delete));
    CHECK(bench.NamePopup() == nullptr && bench.Steps() == steps &&
          bench.Tree().Rows().Size() == 3);
}

// 오른쪽 단추는 그 줄을 고르고 메뉴를 연다. 그룹 메뉴로 옮긴다.
TEST(EditorAnimation_SlotManagerMenus) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.HookQuestions();
    const auto open = [&](StringView name, bool isGroup) noexcept {
        if (bench.Tree().Menu()->IsOpen()) {
            bench.Tree().Menu()->Close();
        }

        return bench.screen.Paint() &&
               bench.screen.Click(bench.EventAt({}, name, isGroup).pointer.position,
                                  input::MouseButton::Right) &&
               bench.Tree().Menu()->IsOpen() && bench.screen.Paint();
    };
    const auto find = [&](StringView text) noexcept {
        return BlendWindowBench::FindRow(bench.Tree().Menu()->MenuContent(), text);
    };
    REQUIRE(open("FaceGroup", true));
    CHECK(bench.IsPicked("FaceGroup", true) && find("Delete Slot Group") != nullptr &&
          find("Rename Slot") == nullptr && find("Add Group") != nullptr);
    REQUIRE(open("Face", false));
    CHECK(bench.IsPicked("Face") && find("Rename Slot") != nullptr &&
          find("Delete Slot") != nullptr && find("Add Slot") != nullptr);
    ui::MenuRow* const groups = find("Set Slot Group to");
    REQUIRE(groups != nullptr && groups->OpenSubMenuFocused(0) && bench.screen.Paint());
    ui::Element* const root = bench.panel->Parent();
    ui::MenuRow* const target = BlendWindowBench::FindRow(root, "DefaultGroup");
    ui::MenuRow* const now = BlendWindowBench::FindRow(root, "FaceGroup");
    REQUIRE(target != nullptr && now != nullptr);
    CHECK(now->IsChecked() && !target->IsChecked());
    target->Invoke();
    REQUIRE(bench.Frame());
    CHECK(bench.questions == 0 && bench.IsIn("Face", "DefaultGroup") && bench.IsPicked("Face"));
}

// 슬롯을 다른 그룹이나 그 그룹의 슬롯에 놓으면 옮긴다. 다른 스켈레톤의 것은 받지 않는다.
TEST(EditorAnimation_SlotManagerDragsSlots) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    const auto face = bench.Drag("Face", SkeletonId);
    const auto foreign = bench.Drag("Face", OtherSkeletonId);
    REQUIRE(face && foreign);
    AnimationSlotTree& tree = bench.Tree();
    CHECK(tree.OnDragOver(bench.EventAt(face, "FaceGroup", true)) == ui::DragOverReply::Reject);
    CHECK(tree.OnDragOver(bench.EventAt(foreign, "DefaultGroup", true)) ==
          ui::DragOverReply::Reject);
    CHECK(!tree.OnDrop(bench.EventAt(foreign, "DefaultGroup", true)));
    const ui::DragEvent drop = bench.EventAt(face, "UpperBody", false);
    REQUIRE(tree.OnDragOver(drop) == ui::DragOverReply::Accept && tree.OnDrop(drop));
    REQUIRE(bench.Frame());
    CHECK(bench.IsIn("Face", "DefaultGroup") && bench.IsPicked("Face"));

    // 끌기 시작한 뒤 슬롯이 없어졌다.
    const auto late = bench.Drag("Face", SkeletonId);
    REQUIRE(late && bench.assets.History().Undo() && bench.Frame());
    REQUIRE(bench.Pick("Face"));
    bench.panel->RemoveSelected();
    REQUIRE(bench.Frame() && bench.IsIn("Face", {}));
    const usize steps = bench.Steps();
    (void)tree.OnDrop(bench.EventAt(late, "FaceGroup", true));
    REQUIRE(bench.Frame());
    CHECK(bench.Steps() == steps && bench.window.notices == 1);
}

// Save는 스켈레톤이 바뀌었고 창이 저장할 수 있을 때만 켜진다.
TEST(EditorAnimation_SlotManagerSavesTheSkeleton) {
    SlotManagerBench bench;
    REQUIRE(bench.ready);
    bench.AllowSaving();
    CHECK(!bench.panel->CanSave());
    bench.panel->AskNewGroup();
    REQUIRE(bench.Type("Legs"));
    REQUIRE(bench.panel->CanSave());
    bench.panel->Save();
    CHECK(bench.window.saves == 1 && bench.window.saved == FixedId(SkeletonId) &&
          !bench.panel->CanSave());
    bench.window.onSave = {};
    bench.panel->AskNewGroup();
    REQUIRE(bench.Type("Tail"));
    CHECK(!bench.panel->CanSave());
}

} // namespace animation_slot_manager_tests_file

#endif
