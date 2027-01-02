#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Rig/Hierarchy/IkRigGoalDragOperation.h"
#include "../Private/Rig/Hierarchy/IkRigMeshButton.h"
#include "../Private/Rig/Hierarchy/IkRigTreeNumbers.h"
#include "IkRigHierarchyTestBench.h"

#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Lists/TreeView.h>

#include <Base/InitializerList.h>

// Hierarchy 탭의 시험이다(Docs/Design/IkRig 6.10절).
namespace ik_rig_hierarchy_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_hierarchy_test_support;

TEST(EditorAnimation_IkRigHierarchy_ShowsGoalsAndSettingsUnderTheirBones) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    const Name hand = bench.rig.Intern("hand_l");
    (void)bench.rig.AddGoal("arm_goal", "hand_l", {&solver, 1});
    REQUIRE(bench.rig.Edits().AddBoneSettings({&hand, 1}, {&solver, 1}) && bench.Frame());
    const Span<const SkeletonItem> items = bench.source->Model().Items();
    const uint32 bone = bench.ItemOf(bench.Bone("hand_l"));
    const uint32 goal = bench.ItemOf(bench.Goal("arm_goal"));
    const uint32 settings = bench.ItemOf(bench.BoneSettings(solver, "hand_l"));
    REQUIRE(bone < items.Size() && goal < items.Size() && settings < items.Size());
    CHECK(items[goal].parent == bone && items[settings].parent == bone);
    // 끝 본까지의 사슬을 움직인다.
    CHECK(bench.source->Facts().IsConnected(bench.Goal("arm_goal"), solver));
    CHECK(bench.source->Facts().IsConnected(bench.Bone("hand_l"), solver));
}

TEST(EditorAnimation_IkRigHierarchy_ARenamedGoalKeepsItsNumber) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const Name goal = bench.rig.AddGoal("arm_goal", "hand_l");
    const IkRigItem item = bench.Goal("arm_goal");
    REQUIRE(bench.Frame() && bench.Pick({&item, 1}));
    const Optional<SkeletonItemRef> before = bench.source->RefOf(item);
    REQUIRE(before && bench.rig.Edits().RenameGoal(goal, "left_goal") && bench.Frame());
    const Optional<SkeletonItemRef> after = bench.source->RefOf(bench.Goal("left_goal"));
    REQUIRE(after);
    CHECK(*after == *before);
    // 고른 것도 따라온다.
    REQUIRE(bench.state.Selection().Items().Size() == 1);
    CHECK(bench.state.Selection().Items()[0] == bench.Goal("left_goal"));
}

TEST(EditorAnimation_IkRigHierarchy_FiltersShowOneKind) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    const Name hand = bench.rig.Intern("hand_l");
    (void)bench.rig.AddGoal("arm_goal", "hand_l", {&solver, 1});
    REQUIRE(bench.rig.Edits().AddBoneSettings({&hand, 1}, {&solver, 1}) && bench.Frame());
    const IkRigItem bone = bench.Bone("hand_l");
    const IkRigItem goal = bench.Goal("arm_goal");
    const IkRigItem settings = bench.BoneSettings(solver, "hand_l");
    CHECK(bench.IsShown(bone) && bench.IsShown(goal) && bench.IsShown(settings));
    ui::ComboButton* const menu = bench.panel->FilterButton();
    REQUIRE(bench.Choose(menu, "Show Only Bones"));
    CHECK(bench.IsShown(bone) && !bench.IsShown(goal) && !bench.IsShown(settings));
    REQUIRE(bench.Choose(menu, "Show Only Goals"));
    CHECK(!bench.IsShown(bone) && bench.IsShown(goal) && !bench.IsShown(settings));
    REQUIRE(bench.Choose(menu, "Show Only Bone Settings"));
    CHECK(!bench.IsShown(bone) && !bench.IsShown(goal) && bench.IsShown(settings));
    REQUIRE(bench.Choose(menu, "Clear Filters"));
    CHECK(bench.IsShown(bone) && bench.IsShown(goal) && bench.IsShown(settings));
}

TEST(EditorAnimation_IkRigHierarchy_HidesBonesNoSolverMoves) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle solver = bench.rig.AddSolver<LimbIkSolverDefinition>();
    (void)bench.rig.AddGoal("arm_goal", "hand_l", {&solver, 1});
    REQUIRE(bench.rig.Edits().SetStartBone({&solver, 1}, bench.rig.Intern("upperarm_l")) &&
            bench.Frame());
    REQUIRE(bench.Choose(bench.panel->FilterButton(), "Hide Unaffected Bones"));
    CHECK(bench.IsShown(bench.Bone("lowerarm_l")));
    CHECK(!bench.IsShown(bench.Bone("foot_r")));
}

TEST(EditorAnimation_IkRigHierarchy_DraggingAGoalMovesItToTheBone) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const Name goal = bench.rig.AddGoal("arm_goal", "hand_l");
    REQUIRE(bench.Frame());
    auto made = SharedPtr<IkRigGoalDragOperation>::TryMake(
        bench.screen.allocator, bench.screen.MakeShaper(), bench.state.Args().rig, goal);
    REQUIRE(made);
    const ui::DragEvent event = {.pointer = {}, .modifiers = {}, .operation = made.Value()};
    const SkeletonTreeKeys& keys = bench.Tree().Keys();
    const uint64 bone = keys.KeyOf(bench.ItemOf(bench.Bone("lowerarm_l")));
    const uint64 self = keys.KeyOf(bench.ItemOf(bench.Goal("arm_goal")));
    // 목표 위에는 놓지 않는다.
    CHECK(!bench.Tree().DropOnRow(self, event));
    CHECK(bench.Tree().DropOnRow(bone, event));
    REQUIRE(bench.Frame());
    CHECK(bench.state.Snapshot().goalBones[0] == bench.rig.Intern("lowerarm_l"));
}

TEST(EditorAnimation_IkRigHierarchy_RenameOpensAHiddenGoal) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    (void)bench.rig.AddGoal("arm_goal", "hand_l");
    REQUIRE(bench.Frame());
    const IkRigItem goal = bench.Goal("arm_goal");
    REQUIRE(bench.Type(bench.panel->Search()->Box(), "foot"));
    REQUIRE(bench.Choose(bench.panel->FilterButton(), "Show Only Bones") && !bench.IsShown(goal));
    REQUIRE(bench.Pick({&goal, 1}) && bench.Run(GenericRenameCommand) && bench.Frame());
    CHECK(bench.IsShown(goal) && bench.panel->Search()->GetText().IsEmpty());
    const IkRigTreeRow* const row = bench.Row(goal);
    REQUIRE(row != nullptr && row->Editor() != nullptr);
    CHECK(row->Editor()->IsInEditMode());
}

TEST(EditorAnimation_IkRigHierarchy_CommandsFollowTheSelection) {
    HierarchyBench bench;
    REQUIRE(bench.ready && bench.Frame());
    const IkRigHierarchyCommands& commands = *bench.commands;
    CHECK(!commands.CanRun(IkRigNewGoalCommand) && !commands.CanRun(IkRigNewChainCommand));
    CHECK(!commands.CanRun(IkRigClearPelvisCommand) &&
          commands.CanRun(IkRigRefreshHierarchyCommand));
    const ObjectHandle body = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    (void)bench.rig.AddGoal("arm_goal", "hand_l");
    REQUIRE(bench.Frame() && bench.PickBone("pelvis"));
    CHECK(commands.CanRun(IkRigNewGoalCommand) && commands.CanRun(IkRigExcludeBoneCommand));
    CHECK(!commands.CanRun(IkRigIncludeBoneCommand) && !commands.CanRun(GenericDeleteCommand));
    // 솔버를 골라야 잇고 정한다.
    CHECK(!commands.CanRun(IkRigSetStartBoneCommand) &&
          !commands.CanRun(IkRigAddBoneSettingsCommand));
    REQUIRE(bench.PickSolver(body));
    CHECK(commands.CanRun(IkRigSetStartBoneCommand) &&
          commands.CanRun(IkRigAddBoneSettingsCommand) &&
          !commands.CanRun(IkRigRemoveBoneSettingsCommand));
    const IkRigItem goal = bench.Goal("arm_goal");
    REQUIRE(bench.Pick({&goal, 1}));
    CHECK(commands.CanRun(IkRigConnectGoalCommand) && !commands.CanRun(IkRigDisconnectGoalCommand));
    CHECK(commands.CanRun(GenericRenameCommand) && commands.CanRun(GenericDeleteCommand));
    CHECK(!commands.CanRun(IkRigNewGoalCommand));
}

TEST(EditorAnimation_IkRigHierarchy_CommandsEditTheRig) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle body = bench.rig.AddSolver<FullBodyIkSolverDefinition>();
    (void)bench.rig.AddGoal("arm_goal", "hand_l");
    REQUIRE(bench.Frame() && bench.PickSolver(body) && bench.PickBone("pelvis"));
    const IkRigSnapshot& rig = bench.state.Snapshot();
    REQUIRE(bench.Run(IkRigSetStartBoneCommand));
    CHECK(bench.rig.Get<FullBodyIkSolverDefinition>(body).settings.rootBone ==
          bench.rig.Intern("pelvis"));
    REQUIRE(bench.Run(IkRigAddBoneSettingsCommand));
    CHECK(rig.solvers[0].boneSettings.Contains(bench.rig.Intern("pelvis")));
    REQUIRE(bench.Run(IkRigRemoveBoneSettingsCommand));
    CHECK(rig.solvers[0].boneSettings.IsEmpty());
    REQUIRE(bench.Run(IkRigExcludeBoneCommand));
    CHECK(rig.excludedBones.Contains(bench.rig.Intern("pelvis")));
    REQUIRE(bench.Run(IkRigIncludeBoneCommand));
    CHECK(rig.excludedBones.IsEmpty());
    REQUIRE(bench.Run(IkRigSetPelvisCommand));
    CHECK(rig.pelvisBone == bench.rig.Intern("pelvis"));
    REQUIRE(bench.Run(IkRigClearPelvisCommand));
    CHECK(rig.pelvisBone.IsNone());
    const IkRigItem goal = bench.Goal("arm_goal");
    REQUIRE(bench.Pick({&goal, 1}) && bench.Run(IkRigConnectGoalCommand));
    CHECK(rig.solvers[0].goals.Size() == 1);
    REQUIRE(bench.Run(IkRigDisconnectGoalCommand));
    CHECK(rig.solvers[0].goals.IsEmpty());
}

TEST(EditorAnimation_IkRigHierarchy_DeleteRemovesTheSelectedGoal) {
    HierarchyBench bench;
    REQUIRE(bench.ready);
    (void)bench.rig.AddGoal("arm_goal", "hand_l");
    const IkRigItem goal = bench.Goal("arm_goal");
    REQUIRE(bench.Frame() && bench.Pick({&goal, 1}));
    REQUIRE(bench.screen.app.SetFocus(0, *bench.Tree().List()));
    REQUIRE(bench.Press(input::Key::Delete) && bench.Frame());
    CHECK(bench.state.Snapshot().goals.IsEmpty());
}

TEST(EditorAnimation_IkRigHierarchy_TheMenuSaysWhenNothingIsSelected) {
    HierarchyBench bench;
    REQUIRE(bench.ready && bench.Frame());
    ui::ActionButton* const add = bench.panel->AddButton();
    REQUIRE(add->Open() && bench.screen.Paint());
    CHECK(BlendWindowBench::FindRow(add->MenuContent(), "New IK Goal") != nullptr);
    // 끝 본이 있는 솔버가 없다.
    CHECK(BlendWindowBench::FindRow(add->MenuContent(), "Set End Bone on Selected Solver") ==
          nullptr);
    add->Close();
    REQUIRE(bench.PickBone("hand_l") && !bench.Choose(add, "Set Start Bone on Selected Solver"));
}

TEST(EditorAnimation_IkRigHierarchy_WithoutAMeshAsksForOne) {
    HierarchyBench bench(false);
    REQUIRE(bench.ready && bench.Frame());
    CHECK(!bench.panel->IsTreeShown() && IsUsable(*bench.panel->MeshButton()) == false);
    CHECK(bench.panel->MeshButton()->GetGeometry().size.x <= 180.0f);
    CHECK(!bench.commands->CanRun(IkRigRefreshHierarchyCommand));
    REQUIRE(bench.rig.Edits().SetPreviewMesh(FixedId(RigMeshId)) && bench.Frame());
    CHECK(bench.panel->IsTreeShown());
}

TEST(EditorAnimation_IkRigHierarchy_RefreshReadsTheMeshAgain) {
    HierarchyBench bench;
    REQUIRE(bench.ready && bench.Frame());
    const SharedPtr<const IkRigMesh> before = bench.state.Mesh();
    REQUIRE(bench.Run(IkRigRefreshHierarchyCommand));
    CHECK(bench.state.Mesh() && bench.state.Mesh().Get() != before.Get());
}

TEST(EditorAnimation_IkRigHierarchy_DoesNothingAfterRelease) {
    HierarchyBench bench;
    REQUIRE(bench.ready && bench.PickBone("hand_l"));
    bench.commands->Release();
    bench.panel->Release();
    REQUIRE(bench.screen.Paint());
    CHECK(!bench.commands->CanRun(IkRigNewGoalCommand));
    bench.commands->Run(IkRigNewGoalCommand);
    bench.commands->RefreshMesh();
    bench.panel->Update();
    bench.Tree().SetTreeFilter({.kinds = IkRigTreeKinds::Goals});
    bench.Tree().BeginRename(bench.rig.Intern("hand_l"));
    CHECK(!bench.add.IsAsking());
}

} // namespace ik_rig_hierarchy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
