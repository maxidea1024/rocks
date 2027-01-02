#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Rig/Chains/IkRigBoneCombo.h"
#include "../Private/Rig/Chains/IkRigChainPanel.h"
#include "../Private/Rig/Chains/IkRigChainRow.h"
#include "IkRigListsTestBench.h"

#include <SkeletonView/SkeletonBonePicker.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TreeView.h>

#include <Base/InitializerList.h>

// IK Retargeting 탭의 시험이다(Docs/Design/IkRig 6.10절).
namespace ik_rig_chain_panel_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_lists_test_support;
using Field = IkRigChainList::BoneField;

namespace {

struct PanelBench : RigListsBench {
    PanelBench() noexcept {
        auto made = SharedPtr<IkRigChainPanel>::TryMake(screen.allocator, screen.allocator);
        ready = ready && made &&
                made.Value()->Initialize(
                    {.list = {.state = &state,
                              .edits = &rigEdits,
                              .bones = bones,
                              .shaper = screen.MakeShaper(),
                              .platform = BlendWindowBench::Clipboard(),
                              .onMirror = Delegate<void(Span<const Name>)>::CreateLambda(
                                  [this](Span<const Name> chains) noexcept {
                                      mirrored += static_cast<uint32>(chains.Size());
                                  })},
                     .onAdd = Delegate<void()>::CreateLambda([this]() noexcept { ++asked; })});
        if (ready) {
            panel = made.Value();
            ready = screen.SetRoot(panel) && Frame();
        }
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Release();
        }

        state.Release();
    }

    bool Frame() noexcept {
        UpdateState();
        panel->Update();
        return screen.Paint();
    }

    // 왼팔(목표 있음), 머리(본 하나), 척추(끝 본 없음)의 차례다.
    bool AddThree() noexcept {
        goal = rig.AddGoal("arm_goal", "hand_l");
        const IkRigChainRequest chains[] = {
            {.name = "LeftArm",
             .startBone = rig.Intern("upperarm_l"),
             .endBone = rig.Intern("hand_l"),
             .goal = goal},
            {.name = "Head", .startBone = rig.Intern("head"), .endBone = rig.Intern("head")},
            {.name = "Spine", .startBone = rig.Intern("spine_01")}};
        Array<Name> made(rig.env.allocator);
        return rig.Edits().AddChains(chains, {}, made) && Frame() && Row("Spine") != nullptr;
    }

    IkRigChainList& List() noexcept {
        return *panel->List();
    }

    IkRigChainRow* Row(StringView chain) noexcept {
        return List().FindRow(rig.Intern(chain));
    }

    // 보이는 행이 차례대로 names인지다.
    bool Lists(Span<const StringView> names) noexcept {
        const ui::ListView& list = *List().List();
        bool isSame = list.RowCount() == names.Size();
        for (usize index = 0; isSame && index < names.Size(); ++index) {
            const Optional<usize> chain = List().ChainOf(list.ItemAtRow(index).key);
            isSame = chain && state.Snapshot().chains[*chain] == rig.Intern(names[index]);
        }

        return isSame;
    }

    bool Filter(StringView text) noexcept {
        return Choose(panel->FilterButton(), text) && Frame();
    }

    // 본의 판을 열고 bone을 누른다.
    bool PickBone(IkRigBoneCombo* combo, StringView bone) noexcept {
        if (combo == nullptr || !IsUsable(*combo) || !combo->Open() || !screen.Paint()) {
            return false;
        }

        auto* const picker = Part<SkeletonBonePicker>(combo->MenuContent());
        if (picker == nullptr || !picker->SetSearchText(bone) || !screen.Paint()) {
            return false;
        }

        // 찾은 글이 이름 전체라 첫 줄이 그 본이다.
        const ui::TreeView& tree = *picker->List();
        return tree.RowCount() > 0 && screen.Click(CenterOf(*tree.ChildAt(0))) &&
               !combo->IsOpen() && Frame();
    }

    SharedPtr<IkRigChainPanel> panel;
    Name goal;
    uint32 mirrored = 0;
    uint32 asked = 0;
};

} // namespace

TEST(EditorAnimation_IkRigChains_ShowTheChainsOfTheRig) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const StringView all[] = {"LeftArm", "Head", "Spine"};
    CHECK(bench.Lists(all));
    IkRigChainRow* const arm = bench.Row("LeftArm");
    REQUIRE(arm != nullptr);
    CHECK(ui::StaticElementCast<ui::EditableTextBox>(*arm->NameBox()).Editor().GetText() ==
          StringView("LeftArm"));
    CHECK(ShowsAs(arm->BoneCombo(Field::Start)->Label()->BoundText(), "upperarm_l"));
    CHECK(ShowsAs(arm->BoneCombo(Field::End)->Label()->BoundText(), "hand_l"));
    CHECK(TipShows(arm->BoneCombo(Field::End), "Bone: hand_l\n\nClick to choose a different bone"));
    CHECK(ShowsAs(bench.Row("Spine")->BoneCombo(Field::End)->Label()->BoundText(), "None"));
    // 스스로 고르는 것은 없다.
    CHECK(bench.state.Selection().Chains().IsEmpty());
}

TEST(EditorAnimation_IkRigChains_PickBonesForAChain) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    REQUIRE(bench.PickBone(bench.Row("Spine")->BoneCombo(Field::End), "spine_03"));
    CHECK(bench.state.Snapshot().chainEndBones[2] == bench.rig.Intern("spine_03"));
    CHECK(ShowsAs(bench.Row("Spine")->BoneCombo(Field::End)->Label()->BoundText(), "spine_03"));
    REQUIRE(bench.PickBone(bench.Row("Spine")->BoneCombo(Field::Start), "spine_02"));
    CHECK(bench.state.Snapshot().chainStartBones[2] == bench.rig.Intern("spine_02"));
    // 다른 사슬은 그대로다.
    CHECK(bench.state.Snapshot().chainEndBones[0] == bench.rig.Intern("hand_l"));
}

TEST(EditorAnimation_IkRigChains_PickThePelvisAndTheRoot) {
    PanelBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.PickBone(bench.panel->PelvisCombo(), "pelvis"));
    REQUIRE(bench.PickBone(bench.panel->RootCombo(), "root"));
    CHECK(bench.state.Snapshot().pelvisBone == bench.rig.Intern("pelvis"));
    CHECK(bench.state.Snapshot().rootBone == bench.rig.Intern("root"));
    CHECK(ShowsAs(bench.panel->PelvisCombo()->Label()->BoundText(), "pelvis"));
    REQUIRE(bench.rig.Undo() && bench.Frame());
    CHECK(ShowsAs(bench.panel->RootCombo()->Label()->BoundText(), "None"));
}

TEST(EditorAnimation_IkRigChains_RenameFollowsTheNewName) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const Name old = bench.rig.Intern("LeftArm");
    REQUIRE(bench.state.Selection().SetChains(Span<const Name>(&old, 1)) && bench.Frame());
    auto& box = ui::StaticElementCast<ui::EditableTextBox>(*bench.Row("LeftArm")->NameBox());
    REQUIRE(Perform(box.Editor(), ui::AccessibleAction::SetText, {.text = "ArmLeft"}) &&
            bench.Frame());
    CHECK(bench.state.Snapshot().chains[0] == bench.rig.Intern("ArmLeft"));
    CHECK(bench.state.Selection().IsChainSelected(bench.rig.Intern("ArmLeft")));

    // 이미 있는 이름이면 다른 이름을 지어 보인다.
    REQUIRE(Perform(box.Editor(), ui::AccessibleAction::SetText, {.text = "Head"}) &&
            bench.Frame());
    const Name made = bench.state.Snapshot().chains[0];
    CHECK(made != bench.rig.Intern("Head"));
    CHECK(bench.List().FindRow(made) != nullptr);
}

TEST(EditorAnimation_IkRigChains_TheGoalCellListsNoneAndTheGoals) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    auto* const box = Part<ui::SearchableComboBox>(bench.Row("Spine")->GoalCombo());
    REQUIRE(box != nullptr && box->IsEnabled());
    REQUIRE(box->OptionCount() == 2);
    CHECK(box->OptionAt(1) == "arm_goal");
    REQUIRE(bench.rig.Edits().SetChainGoal(bench.rig.Intern("Spine"), bench.goal) && bench.Frame());
    CHECK(bench.state.Snapshot().chainGoals[2] == bench.goal);
}

TEST(EditorAnimation_IkRigChains_FiltersNarrowTheList) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    REQUIRE(bench.Filter("Hide Single Bone Chains"));
    const StringView many[] = {"LeftArm", "Spine"};
    CHECK(bench.Lists(many));
    REQUIRE(bench.Filter("Show Only Chains Missing Bones"));
    const StringView missing[] = {"Spine"};
    CHECK(bench.Lists(missing));
    REQUIRE(bench.Filter("Clear Filters"));
    const StringView all[] = {"LeftArm", "Head", "Spine"};
    CHECK(bench.Lists(all) && bench.List().Filter() == IkRigChainFilter{});
    REQUIRE(bench.Filter("Show Only IK Chains"));
    const StringView ik[] = {"LeftArm"};
    CHECK(bench.Lists(ik));
}

// 이름뿐 아니라 본과 목표로도 찾는다.
TEST(EditorAnimation_IkRigChains_SearchLooksAtEveryColumn) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const StringView arm[] = {"LeftArm"};
    for (const StringView text : {StringView("leftarm"), StringView("UPPERARM"),
                                  StringView("hand_l"), StringView("arm_goal")}) {
        REQUIRE(bench.List().SetSearchText(text) && bench.Frame());
        CHECK(bench.Lists(arm));
    }

    REQUIRE(bench.List().SetSearchText("nothing") && bench.Frame());
    CHECK(bench.Lists({}));
    REQUIRE(bench.List().SetSearchText("  ") && bench.Frame());
    CHECK(bench.List().List()->RowCount() == 3);
}

// 거르기가 감춘 사슬은 고른 채로 남는다.
TEST(EditorAnimation_IkRigChains_AHiddenChainStaysSelected) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const Name spine = bench.rig.Intern("Spine");
    REQUIRE(bench.state.Selection().SetChains(Span<const Name>(&spine, 1)) && bench.Frame());
    CHECK(bench.List().List()->SelectedKeys().Size() == 1);
    REQUIRE(bench.Filter("Show Only IK Chains"));
    CHECK(bench.state.Selection().IsChainSelected(spine));
    REQUIRE(bench.Filter("Clear Filters"));
    CHECK(bench.List().List()->IsSelected(3));
}

TEST(EditorAnimation_IkRigChains_MarkTheBonesThatCannotBeUsed) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    CHECK(bench.List().BoneProblem(0, Field::Start).IsEmpty());
    CHECK(bench.List().BoneProblem(2, Field::End).IsEmpty());
    IkRigEdits edits = bench.rig.Edits();
    REQUIRE(edits.SetChainEndBone(bench.rig.Intern("LeftArm"), bench.rig.Intern("tail")));
    REQUIRE(edits.SetChainEndBone(bench.rig.Intern("Spine"), bench.rig.Intern("foot_l")));
    REQUIRE(edits.SetPelvisBone(bench.rig.Intern("tail")) && bench.Frame());
    CHECK(bench.List().BoneProblem(0, Field::Start).IsEmpty());
    CHECK(!bench.List().BoneProblem(0, Field::End).IsEmpty());
    // 척추에서 발로는 내려갈 수 없다. 두 칸 모두 알린다.
    CHECK(!bench.List().BoneProblem(2, Field::Start).IsEmpty());
    CHECK(!bench.List().BoneProblem(2, Field::End).IsEmpty());
    CHECK(ShowsAs(bench.panel->PelvisCombo()->Label()->BoundText(), "tail"));
}

TEST(EditorAnimation_IkRigChains_RemoveByKeyAndByButton) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const Name two[] = {bench.rig.Intern("LeftArm"), bench.rig.Intern("Spine")};
    REQUIRE(bench.state.Selection().SetChains(two) && bench.Frame());
    const usize records = bench.rig.History().UndoCount();
    REQUIRE(bench.screen.app.SetFocus(0, *bench.List().List()));
    REQUIRE(bench.Press(input::Key::Delete) && bench.Frame());
    const StringView head[] = {"Head"};
    CHECK(bench.Lists(head));
    CHECK(bench.rig.History().UndoCount() == records + 1);
    CHECK(bench.state.Selection().Chains().IsEmpty());
    REQUIRE(Press(bench.Row("Head")->RemoveButton()) && bench.Frame());
    CHECK(bench.Lists({}));
}

// 이름을 고치는 동안의 Delete는 글자를 지운다.
TEST(EditorAnimation_IkRigChains_DeleteInTheNameBoxKeepsTheChain) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const Name arm = bench.rig.Intern("LeftArm");
    REQUIRE(bench.state.Selection().SetChains(Span<const Name>(&arm, 1)) && bench.Frame());
    auto& box = ui::StaticElementCast<ui::EditableTextBox>(*bench.Row("LeftArm")->NameBox());
    REQUIRE(bench.screen.app.SetFocus(0, box.Editor()));
    REQUIRE(bench.Press(input::Key::Delete) && bench.Frame());
    CHECK(bench.state.Snapshot().chains.Size() == 3);
}

TEST(EditorAnimation_IkRigChains_TheContextMenuSortsAndMirrors) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    // 고르지 않은 줄을 오른쪽으로 누르면 그 줄만 고른다.
    const Vec2 at = bench.CenterOf(*bench.Row("Head"));
    REQUIRE(bench.screen.Click(at, input::MouseButton::Right) && bench.screen.Paint());
    const Name head = bench.rig.Intern("Head");
    CHECK(bench.state.Selection().IsChainSelected(head) &&
          bench.state.Selection().Chains().Size() == 1);
    CHECK(bench.List().CanMirror() && bench.List().CanSort());
    bench.List().MirrorSelected();
    CHECK(bench.mirrored == 1);
    bench.List().SortChains();
    REQUIRE(bench.Frame());
    CHECK(bench.state.Snapshot().chains[0] == bench.rig.Intern("Spine"));
    CHECK(bench.state.Selection().IsChainSelected(head));
}

TEST(EditorAnimation_IkRigChains_NothingCanBePickedWithoutAMesh) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree() && IsUsable(*bench.panel->AddButton()));
    REQUIRE(bench.panel->AddButton()->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}));
    CHECK(bench.asked == 1);
    REQUIRE(bench.rig.Edits().SetPreviewMesh({}) && bench.Frame());
    CHECK(!IsUsable(*bench.panel->AddButton()));
    CHECK(!IsUsable(*bench.panel->PelvisCombo()) && !IsUsable(*bench.List().List()));
    CHECK(!bench.List().CanSort() && !bench.List().CanMirror());
    CHECK(bench.List().BoneProblem(0, Field::Start).IsEmpty());
}

TEST(EditorAnimation_IkRigChains_DoNothingAfterRelease) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const SharedPtr<ui::Element> box =
        bench.Row("LeftArm")->FindChild(bench.Row("LeftArm")->NameBox());
    bench.panel->Release();
    REQUIRE(bench.screen.Paint());
    CHECK(bench.List().List()->RowCount() == 0);
    bench.panel->Update();
    bench.List().RemoveSelected();
    bench.List().SortChains();
    REQUIRE(bench.List().SetSearchText("arm"));
    // 목록보다 오래 남은 칸도 에셋을 고치지 않는다.
    REQUIRE(box);
    (void)ui::StaticElementCast<ui::EditableTextBox>(*box).Editor().PerformAccessibleAction(
        ui::AccessibleAction::SetText, {.text = "Late"});
    bench.UpdateState();
    CHECK(bench.state.Snapshot().chains[0] == bench.rig.Intern("LeftArm"));
}

} // namespace ik_rig_chain_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
