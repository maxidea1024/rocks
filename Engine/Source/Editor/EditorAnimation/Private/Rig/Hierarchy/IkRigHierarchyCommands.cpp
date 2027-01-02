#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigHierarchyCommands.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreviewCommandList.h"
#include "../IkRigActions.h"
#include "../IkRigEdits.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"
#include "../Questions/IkRigAddTask.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <UiCore/KeyChord.h>
#include <UiCore/KeyEvent.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_hierarchy_commands {

struct CommandText {
    Guid id;
    TextLiteral name;
    TextLiteral description;
};

// UE FIKRigSkeletonCommands의 글이다.
constexpr CommandText Commands[] = {
    {IkRigNewGoalCommand, Loc("IkRigEditor.Commands.NewGoal", "New IK Goal"),
     Loc("IkRigEditor.Commands.NewGoalToolTip", "Add new IK goal at the selected bone.")},
    {IkRigConnectGoalCommand,
     Loc("IkRigEditor.Commands.ConnectGoal", "Connect Goal to Selected Solver"),
     Loc("IkRigEditor.Commands.ConnectGoalToolTip", "Connect this goal to the selected solver.")},
    {IkRigDisconnectGoalCommand,
     Loc("IkRigEditor.Commands.DisconnectGoal", "Disconnect Goal from Selected Solver"),
     Loc("IkRigEditor.Commands.DisconnectGoalToolTip",
         "Disconnect this goal from the selected solver.")},
    {IkRigSetStartBoneCommand,
     Loc("IkRigEditor.Commands.SetStartBone", "Set Start Bone on Selected Solver"),
     Loc("IkRigEditor.Commands.SetStartBoneToolTip", "Set the Start Bone on the selected solver.")},
    {IkRigSetEndBoneCommand,
     Loc("IkRigEditor.Commands.SetEndBone", "Set End Bone on Selected Solver"),
     Loc("IkRigEditor.Commands.SetEndBoneToolTip", "Set End Bone on selected solver.")},
    {IkRigAddBoneSettingsCommand,
     Loc("IkRigEditor.Commands.AddBoneSettings", "Add Settings to Selected Bone"),
     Loc("IkRigEditor.Commands.AddBoneSettingsToolTip",
         "Apply settings to the selected bone for the selected solver (defined per-solver for "
         "limits, stiffness etc).")},
    {IkRigRemoveBoneSettingsCommand,
     Loc("IkRigEditor.Commands.RemoveBoneSettings", "Remove Settings on Selected Bone"),
     Loc("IkRigEditor.Commands.RemoveBoneSettingsToolTip",
         "Remove all settings on the selected bone for the selected solver.")},
    {IkRigExcludeBoneCommand,
     Loc("IkRigEditor.Commands.ExcludeBone", "Exclude Selected Bone From Solve"),
     Loc("IkRigEditor.Commands.ExcludeBoneToolTip", "Ignore bone in all solvers.")},
    {IkRigIncludeBoneCommand,
     Loc("IkRigEditor.Commands.IncludeBone", "Include Selected Bone In Solve"),
     Loc("IkRigEditor.Commands.IncludeBoneToolTip", "Include bone in all solvers.")},
    {IkRigNewChainCommand, Loc("IkRigEditor.Commands.NewChain", "New Retarget Chain..."),
     Loc("IkRigEditor.Commands.NewChainToolTip",
         "Create a new retarget bone chain from the selected bones.")},
    {IkRigSetPelvisCommand, Loc("IkRigEditor.Commands.SetPelvis", "Set Pelvis"),
     Loc("IkRigEditor.Commands.SetPelvisToolTip", "Set the Pelvis bone used for retargeting.")},
    {IkRigClearPelvisCommand, Loc("IkRigEditor.Commands.ClearPelvis", "Clear Pelvis"),
     Loc("IkRigEditor.Commands.ClearPelvisToolTip", "Clear the Pelvis bone used for retargeting.")},
    {IkRigRefreshHierarchyCommand,
     Loc("IkRigEditor.Commands.RefreshHierarchy", "Refresh Hierarchy"),
     Loc("IkRigEditor.Commands.RefreshHierarchyToolTip",
         "Reload bones from current skeletal mesh.")},
};

constexpr Guid GenericIds[] = {GenericDeleteCommand, GenericRenameCommand};

constexpr TextLiteral NothingSelectedText =
    Loc("IkRigEditor.Hierarchy.NothingSelected", "Nothing selected.");
constexpr TextLiteral GoalsHeading = Loc("IkRigEditor.Hierarchy.Goals", "Goals");
constexpr TextLiteral ConnectHeading =
    Loc("IkRigEditor.Hierarchy.Connect", "Connect Goals To Solvers");
constexpr TextLiteral BoneSettingsHeading =
    Loc("IkRigEditor.Hierarchy.BoneSettingsHeading", "Bone Settings");
constexpr TextLiteral ExcludeHeading = Loc("IkRigEditor.Hierarchy.Exclude", "Exclude Bones");
constexpr TextLiteral RetargetingHeading = Loc("IkRigEditor.Hierarchy.Retargeting", "Retargeting");
constexpr TextLiteral HierarchyHeading = Loc("IkRigEditor.Hierarchy.Heading", "Hierarchy");

} // namespace ik_rig_hierarchy_commands

Result<void> DefineIkRigHierarchyCommands(ui::CommandSet& set, const Text& category) noexcept {
    for (const ik_rig_hierarchy_commands::CommandText& command :
         ik_rig_hierarchy_commands::Commands) {
        ui::KeyChord chord;
        if (command.id == IkRigNewGoalCommand) {
            chord = {.key = input::Key::N, .control = true};
        }

        if (auto added = set.Add(command.id, Text(command.name), Text(command.description),
                                 {.primary = chord, .secondary = {}}, category);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> IkRigHierarchyCommands::Start(StartArgs&& args) noexcept {
    using namespace ik_rig_hierarchy_commands;
    if (args.state == nullptr || args.edits == nullptr || !args.actions || args.add == nullptr ||
        !args.set || args.bindings == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (rig_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto rig = MakeOwnedCommandList(allocator_, args.set, *args.bindings);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    Result<void> mapped = Result<void>::Success();
    for (const CommandText& command : Commands) {
        mapped = mapped ? Map(*rig.Value(), {&command.id, 1}) : Move(mapped);
    }

    // 공용 셋은 셸의 것이라 창보다 오래 산다.
    if (const ui::CommandSet* const parent = args.set->Parent(); mapped && parent != nullptr) {
        auto generic =
            SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *parent, *args.bindings);
        mapped =
            generic ? Map(*generic.Value(), GenericIds) : Result<void>::Failure(generic.Error());
        generic_ = mapped ? Move(generic.Value()) : SharedPtr<ui::CommandList>();
    }

    if (mapped) {
        rig_ = Move(rig.Value());
        args_ = Move(args);
    }

    return mapped;
}

Result<void> IkRigHierarchyCommands::Map(ui::CommandList& list,
                                         Span<const Guid> commands) noexcept {
    const WeakPtr<IkRigHierarchyCommands> weak = WeakFromThis();
    for (const Guid& command : commands) {
        auto mapped = list.Map(
            command, {.execute = Delegate<void()>::CreateLambda([weak, command]() noexcept {
                          if (const SharedPtr<IkRigHierarchyCommands> self = weak.Lock()) {
                              self->Run(command);
                          }
                      }),
                      .canExecute = Delegate<bool()>::CreateLambda([weak, command]() noexcept {
                          const SharedPtr<IkRigHierarchyCommands> self = weak.Lock();
                          return self && self->CanRun(command);
                      })});
        if (!mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

void IkRigHierarchyCommands::Release() noexcept {
    args_ = {};
}

// ---- 켜지는 때 ----

bool IkRigHierarchyCommands::HasOnlyBones() const noexcept {
    const Span<const IkRigItem> items = args_.state->Selection().Items();
    for (const IkRigItem& item : items) {
        if (item.kind != IkRigItemKind::Bone) {
            return false;
        }
    }

    return !items.IsEmpty();
}

bool IkRigHierarchyCommands::CanLink(bool isConnected) const noexcept {
    const IkRigSelection& selection = args_.state->Selection();
    for (const ObjectHandle object : selection.Solvers()) {
        const IkRigSolverSnapshot* const solver = args_.state->Snapshot().FindSolver(object);
        if (solver == nullptr || !solver->takesGoals) {
            continue;
        }

        for (const IkRigItem& item : selection.Items()) {
            if (item.kind == IkRigItemKind::Goal &&
                solver->goals.Contains(item.name) == isConnected) {
                return true;
            }
        }
    }

    return false;
}

bool IkRigHierarchyCommands::CanSetBone(bool isStart) const noexcept {
    const IkRigSelection& selection = args_.state->Selection();
    if (selection.Names(IkRigItemKind::Bone).Size() != 1) {
        return false;
    }

    for (const ObjectHandle object : selection.Solvers()) {
        const IkRigSolverSnapshot* const solver = args_.state->Snapshot().FindSolver(object);
        if (solver != nullptr && (isStart ? solver->hasStartBone : solver->hasEndBone)) {
            return true;
        }
    }

    return false;
}

bool IkRigHierarchyCommands::CanEditBoneSettings(bool hasSettings) const noexcept {
    const IkRigSelection& selection = args_.state->Selection();
    for (const ObjectHandle object : selection.Solvers()) {
        const IkRigSolverSnapshot* const solver = args_.state->Snapshot().FindSolver(object);
        if (solver == nullptr || !solver->hasBoneSettings) {
            continue;
        }

        for (const IkRigItem& item : selection.Items()) {
            if (item.kind == IkRigItemKind::Bone &&
                solver->boneSettings.Contains(item.name) == hasSettings) {
                return true;
            }
        }
    }

    return false;
}

bool IkRigHierarchyCommands::CanExclude(bool isExcluded) const noexcept {
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind == IkRigItemKind::Bone &&
            args_.state->Snapshot().excludedBones.Contains(item.name) == isExcluded) {
            return true;
        }
    }

    return false;
}

bool IkRigHierarchyCommands::CanRun(Guid command) const noexcept {
    if (args_.state == nullptr) {
        return false;
    }

    if (command == IkRigRefreshHierarchyCommand) {
        return !args_.state->PreviewMesh().IsNull();
    }

    if (!args_.state->CanEdit()) {
        return false;
    }

    const IkRigSelection& selection = args_.state->Selection();
    if (command == GenericDeleteCommand) {
        return args_.actions->CanRemoveSelected();
    }

    if (command == GenericRenameCommand) {
        return selection.Items().Size() == 1 && selection.Items()[0].kind == IkRigItemKind::Goal;
    }

    if (command == IkRigNewGoalCommand) {
        return HasOnlyBones();
    }

    if (command == IkRigConnectGoalCommand || command == IkRigDisconnectGoalCommand) {
        return CanLink(command == IkRigDisconnectGoalCommand);
    }

    if (command == IkRigSetStartBoneCommand || command == IkRigSetEndBoneCommand) {
        return CanSetBone(command == IkRigSetStartBoneCommand);
    }

    if (command == IkRigAddBoneSettingsCommand || command == IkRigRemoveBoneSettingsCommand) {
        return CanEditBoneSettings(command == IkRigRemoveBoneSettingsCommand);
    }

    if (command == IkRigExcludeBoneCommand || command == IkRigIncludeBoneCommand) {
        return CanExclude(command == IkRigIncludeBoneCommand);
    }

    if (command == IkRigClearPelvisCommand) {
        return !args_.state->Snapshot().pelvisBone.IsNone();
    }

    const bool hasBone = !selection.Names(IkRigItemKind::Bone).IsEmpty();
    return hasBone && (command == IkRigSetPelvisCommand ||
                       (command == IkRigNewChainCommand && args_.state->Mesh()));
}

// ---- 부르기 ----

void IkRigHierarchyCommands::ShowItems() noexcept {
    IkRigSelection& selection = args_.state->Selection();
    // 같은 것을 다시 고르면 세부 창이 보일 목록만 바뀐다.
    if (auto shown = selection.SetItems(selection.Items()); !shown) {
        Log::Warning(LogEditorAnimation, "The edited IK rig bones could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void IkRigHierarchyCommands::RefreshMesh() noexcept {
    if (args_.state != nullptr) {
        args_.state->RequestReload();
    }
}

void IkRigHierarchyCommands::RunSolverEdit(Guid command) noexcept {
    IkRigSelection& selection = args_.state->Selection();
    IkRigEdits& edits = *args_.edits;
    const Span<const ObjectHandle> solvers = selection.Solvers();
    const Array<Name> bones = selection.Names(IkRigItemKind::Bone);
    const Array<Name> goals = selection.Names(IkRigItemKind::Goal);
    if (command == IkRigConnectGoalCommand) {
        (void)edits.ConnectGoals(goals.View(), solvers);
    } else if (command == IkRigDisconnectGoalCommand) {
        (void)edits.DisconnectGoals(goals.View(), solvers);
    } else if (command == IkRigAddBoneSettingsCommand ||
               command == IkRigRemoveBoneSettingsCommand) {
        const bool isAdding = command == IkRigAddBoneSettingsCommand;
        if (isAdding ? edits.AddBoneSettings(bones.View(), solvers)
                     : edits.RemoveBoneSettings(bones.View(), solvers)) {
            ShowItems();
        }
    } else if (!bones.IsEmpty()) {
        const bool isStart = command == IkRigSetStartBoneCommand;
        const auto done =
            isStart ? edits.SetStartBone(solvers, bones[0]) : edits.SetEndBone(solvers, bones[0]);
        if (done) {
            // 바뀐 칸은 솔버의 세부에 있다.
            (void)selection.SetSolvers(solvers);
        }
    }
}

void IkRigHierarchyCommands::Run(Guid command) noexcept {
    if (!CanRun(command)) {
        return;
    }

    // 실패는 편집이 알린다. 그 알림이 창을 닫을 수 있어 이것을 쥔다.
    const SharedPtr<IkRigHierarchyCommands> self = SharedFromThis();
    const IkRigSelection& selection = args_.state->Selection();
    const Array<Name> bones = selection.Names(IkRigItemKind::Bone);
    if (command == GenericDeleteCommand) {
        const SharedPtr<IkRigActions> actions = args_.actions;
        actions->RemoveSelected();
    } else if (command == GenericRenameCommand) {
        args_.beginRename.ExecuteIfBound(selection.Items()[0].name, user_);
    } else if (command == IkRigNewGoalCommand) {
        args_.add->AddGoals();
    } else if (command == IkRigNewChainCommand) {
        args_.add->AddChains();
    } else if (command == IkRigExcludeBoneCommand || command == IkRigIncludeBoneCommand) {
        (void)args_.edits->SetBonesExcluded(bones.View(), command == IkRigExcludeBoneCommand);
    } else if (command == IkRigSetPelvisCommand) {
        (void)args_.edits->SetPelvisBone(bones[0]);
    } else if (command == IkRigClearPelvisCommand) {
        (void)args_.edits->SetPelvisBone({});
    } else if (command == IkRigRefreshHierarchyCommand) {
        RefreshMesh();
    } else {
        RunSolverEdit(command);
    }
}

bool IkRigHierarchyCommands::ProcessKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type != input::InputEventType::KeyDown) {
        return false;
    }

    user_ = key.user;
    return (generic_ && generic_->Process(key.chord, key.input.repeat)) ||
           (rig_ && rig_->Process(key.chord, key.input.repeat));
}

// ---- 메뉴 ----

Result<void> IkRigHierarchyCommands::AddNothingSelected(ui::MenuBuilder& menu) const noexcept {
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto label = ui::MakePlainLabel(allocator_, args_.shaper,
                                    Text(ik_rig_hierarchy_commands::NothingSelectedText),
                                    ui::NormalFontSize);
    if (!line || !label) {
        return Result<void>::Failure(!line ? line.Error() : label.Error());
    }

    auto added = line.Value()->TryAddSlot(label.Value(), {.alignment = ui::StackAlignment::Center});
    if (added) {
        menu.AddWidget(Text(), SharedPtr<ui::Element>(line.Value()));
    }

    return added;
}

void IkRigHierarchyCommands::FillMenu(ui::MenuBuilder& menu) const noexcept {
    using namespace ik_rig_hierarchy_commands;
    if (!rig_ || args_.state == nullptr) {
        return;
    }

    if (args_.state->Selection().Items().IsEmpty()) {
        if (auto added = AddNothingSelected(menu); !added) {
            Log::Warning(LogEditorAnimation,
                         "The IK rig menu could not say that nothing is selected ({Error})",
                         ErrorCodeName(added.Error()));
        }
    }

    menu.BeginSection(Text(GoalsHeading));
    menu.AddCommand(IkRigNewGoalCommand, *rig_);
    menu.BeginSection(Text(ConnectHeading));
    menu.AddCommand(IkRigConnectGoalCommand, *rig_);
    menu.AddCommand(IkRigDisconnectGoalCommand, *rig_);
    menu.BeginSection(Text(BoneSettingsHeading));
    menu.AddCommand(IkRigSetStartBoneCommand, *rig_);
    // 끝 본이 있는 솔버는 드물다. 쓸 수 있을 때만 보인다(UE).
    if (CanRun(IkRigSetEndBoneCommand)) {
        menu.AddCommand(IkRigSetEndBoneCommand, *rig_);
    }

    menu.AddCommand(IkRigAddBoneSettingsCommand, *rig_);
    menu.AddCommand(IkRigRemoveBoneSettingsCommand, *rig_);
    menu.BeginSection(Text(ExcludeHeading));
    menu.AddCommand(IkRigExcludeBoneCommand, *rig_);
    menu.AddCommand(IkRigIncludeBoneCommand, *rig_);
    menu.BeginSection(Text(RetargetingHeading));
    menu.AddCommand(IkRigSetPelvisCommand, *rig_);
    menu.AddCommand(IkRigClearPelvisCommand, *rig_);
    menu.AddCommand(IkRigNewChainCommand, *rig_);
    menu.BeginSection(Text(HierarchyHeading));
    menu.AddCommand(IkRigRefreshHierarchyCommand, *rig_);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
