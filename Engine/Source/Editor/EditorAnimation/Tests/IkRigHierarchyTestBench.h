#pragma once

#include "../Private/Rig/Hierarchy/IkRigHierarchyCommands.h"
#include "../Private/Rig/Hierarchy/IkRigHierarchyPanel.h"
#include "../Private/Rig/Hierarchy/IkRigTree.h"
#include "../Private/Rig/Hierarchy/IkRigTreeRow.h"
#include "../Private/Rig/Hierarchy/IkRigTreeSource.h"
#include "../Private/Rig/IkRigActions.h"
#include "../Private/Rig/IkRigCommands.h"
#include "../Private/Rig/Questions/IkRigAddTask.h"
#include "AnimationEditorShellTestBench.h"
#include "IkRigListsTestBench.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Input/InputTypes.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// Hierarchy 탭과, 새 목표와 새 사슬을 묻는 창의 장면이다(Docs/Design/IkRig 6.15절).
namespace rocks::editor::ik_rig_hierarchy_test_support {

using namespace ik_rig_lists_test_support;
using animation_editor_shell_test_support::RecordingModals;

// 공용 편집 셋의 지우기와 이름 바꾸기다.
inline bool AddGenericCommands(ui::CommandSet& set) noexcept {
    return set.Add(GenericDeleteCommand, Text::FromValue("Delete"), Text(),
                   {.primary = {.key = input::Key::Delete}, .secondary = {}}, Text()) &&
           set.Add(GenericRenameCommand, Text::FromValue("Rename"), Text(),
                   {.primary = {.key = input::Key::F2}, .secondary = {}}, Text());
}

struct HierarchyBench : RigListsBench {
    explicit HierarchyBench(bool hasMesh = true) noexcept
        : generic(screen.allocator), bindings(screen.allocator), add(screen.allocator) {
        screen.size = {500, 900};
        ready = ready && AddGenericCommands(generic) && StartParts() &&
                (hasMesh || rig.Edits().SetPreviewMesh({})) && screen.SetRoot(panel) && Frame();
    }

    ~HierarchyBench() noexcept {
        add.Release();
        if (commands) {
            commands->Release();
        }

        if (panel) {
            panel->Release();
        }

        if (actions) {
            actions->Release();
        }

        if (set) {
            (void)set->SetParent(nullptr);
        }

        state.Release();
    }

    bool StartParts() noexcept {
        Allocator& allocator = screen.allocator;
        auto madeSet = SharedPtr<ui::CommandSet>::TryMake(allocator, allocator);
        auto madeActions = SharedPtr<IkRigActions>::TryMake(allocator, allocator);
        auto madeSource = SharedPtr<IkRigTreeSource>::TryMake(allocator, allocator);
        auto madeCommands = SharedPtr<IkRigHierarchyCommands>::TryMake(allocator, allocator);
        auto madePanel = SharedPtr<IkRigHierarchyPanel>::TryMake(allocator, allocator);
        auto madeModals = SharedPtr<RecordingModals>::TryMake(allocator, dialogApp);
        if (!madeSet || !madeActions || !madeSource || !madeCommands || !madePanel || !madeModals ||
            !DefineIkRigCommands(*madeSet.Value(), allocator) ||
            !madeSet.Value()->SetParent(&generic)) {
            return false;
        }

        set = madeSet.Value();
        actions = madeActions.Value();
        source = madeSource.Value();
        commands = madeCommands.Value();
        panel = madePanel.Value();
        modals = madeModals.Value();
        const auto notify = [this](const IkRigNotice&) noexcept { ++notices; };
        actions->Start({.state = &state,
                        .edits = &rigEdits,
                        .notify = IkRigActions::NoticeHandler::CreateLambda(notify)});
        return add.Start(
                   {.state = &state,
                    .edits = &rigEdits,
                    .shaper = screen.MakeShaper(),
                    .platform = BlendWindowBench::Clipboard(),
                    .findAnchor = Delegate<const ui::Element*()>::CreateLambda(
                        [this]() noexcept { return static_cast<const ui::Element*>(panel.Get()); }),
                    .notify = IkRigActions::NoticeHandler::CreateLambda(notify)}) &&
               source->Start(state, TextContextSnapshot::Source()) &&
               commands->Start({.state = &state,
                                .edits = &rigEdits,
                                .actions = actions,
                                .add = &add,
                                .set = set,
                                .bindings = &bindings,
                                .shaper = screen.MakeShaper(),
                                .beginRename = Delegate<void(Name, uint32)>::CreateLambda(
                                    [this](Name goal, uint32 user) noexcept {
                                        panel->Tree()->BeginRename(goal, user);
                                    })}) &&
               panel->Initialize({.tree = {.state = &state,
                                           .edits = &rigEdits,
                                           .source = source,
                                           .commands = commands,
                                           .shaper = screen.MakeShaper(),
                                           .platform = BlendWindowBench::Clipboard()}}) &&
               screen.app.SetModalWindowService(modals) && dialogApp.SetModalWindowService(modals);
    }

    // 창이 프레임마다 하는 일이다.
    bool Frame() noexcept {
        UpdateState();
        panel->Update();
        return screen.Paint();
    }

    IkRigTree& Tree() noexcept {
        return *panel->Tree();
    }

    IkRigItem Bone(StringView name) noexcept {
        return {.kind = IkRigItemKind::Bone, .name = rig.Intern(name)};
    }

    IkRigItem Goal(StringView name) noexcept {
        return {.kind = IkRigItemKind::Goal, .name = rig.Intern(name)};
    }

    IkRigItem BoneSettings(ObjectHandle solver, StringView bone) noexcept {
        return {.kind = IkRigItemKind::BoneSettings, .name = rig.Intern(bone), .solver = solver};
    }

    bool Pick(Span<const IkRigItem> items) noexcept {
        return state.Selection().SetItems(items) && Frame();
    }

    bool PickBone(StringView name) noexcept {
        const IkRigItem item = Bone(name);
        return Pick({&item, 1});
    }

    bool PickSolver(ObjectHandle solver) noexcept {
        return state.Selection().SetSolvers({&solver, 1}) && Frame();
    }

    // 트리의 항목 번호다. 행이 없으면 모델의 크기를 넘는 값이다.
    uint32 ItemOf(const IkRigItem& item) noexcept {
        const Optional<SkeletonItemRef> ref = source->RefOf(item);
        return ref ? source->Model().Find(*ref) : ~0u;
    }

    bool IsShown(const IkRigItem& item) noexcept {
        const Optional<SkeletonItemRef> ref = source->RefOf(item);
        return ref && Tree().Filter().IsVisible(source->Model().Find(*ref));
    }

    IkRigTreeRow* Row(const IkRigItem& item) noexcept {
        return Tree().FindRigRow(ItemOf(item));
    }

    bool Run(Guid command) noexcept {
        const bool canRun = commands->CanRun(command);
        commands->Run(command);
        return canRun && Frame();
    }

    // 열린 물음의 단추를 누르고 창을 맞춘다.
    bool Answer(usize button) noexcept {
        ui::CustomDialog* const dialog = add.Question().Dialog();
        return dialog != nullptr && dialog->PressButton(button) && Frame();
    }

    // 창의 X를 누른 것과 같다.
    bool Dismiss() noexcept {
        ui::CustomDialog* const dialog = add.Question().Dialog();
        return dialog != nullptr && dialog->Close() && Frame();
    }

    // 칸의 글을 모두 골라 친 것과 같다.
    bool Type(ui::EditableTextBox* box, StringView text) noexcept {
        return box != nullptr &&
               box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText,
                                                     {.text = text}) &&
               Frame();
    }

    usize Steps() noexcept {
        return rig.History().UndoCount();
    }

    ui::CommandSet generic;
    ui::BindingManager bindings;
    ui::Application dialogApp{screen.allocator};
    SharedPtr<RecordingModals> modals;
    SharedPtr<ui::CommandSet> set;
    SharedPtr<IkRigActions> actions;
    IkRigAddTask add;
    SharedPtr<IkRigTreeSource> source;
    SharedPtr<IkRigHierarchyCommands> commands;
    SharedPtr<IkRigHierarchyPanel> panel;
    uint32 notices = 0;
};

} // namespace rocks::editor::ik_rig_hierarchy_test_support
