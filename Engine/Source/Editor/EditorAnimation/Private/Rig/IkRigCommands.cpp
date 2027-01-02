#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigCommands.h"

#include "../Preview/AnimationPreviewCommandList.h"
#include "../Preview/AnimationPreviewCommands.h"
#include "../Preview/AnimationSkeletonCommands.h"
#include "Hierarchy/IkRigHierarchyCommands.h"
#include "IkRigActions.h"
#include "Preview/IkRigPreview.h"

#include <Core/Delegate.h>
#include <Core/Move.h>
#include <EditorAnimation/IkRigEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace ik_rig_commands {

constexpr TextLiteral CategoryText = Loc("IkRigEditor.Commands.Category", "IK Rig Editor");

struct CommandText {
    Guid id;
    TextLiteral name;
    TextLiteral description;
};

constexpr CommandText Commands[] = {
    {IkRigResetCommand, Loc("IkRigEditor.Commands.Reset", "Reset"),
     Loc("IkRigEditor.Commands.ResetToolTip", "Reset state of the rig and goals to initial pose.")},
    {IkRigAutoChainsCommand, Loc("IkRigEditor.Commands.AutoChains", "Auto Create Retarget Chains"),
     Loc("IkRigEditor.Commands.AutoChainsToolTip",
         "Compares the skeleton against known templates to automatically split it into retarget "
         "chains.")},
    {IkRigAutoIkCommand, Loc("IkRigEditor.Commands.AutoIk", "Auto Create IK"),
     Loc("IkRigEditor.Commands.AutoIkToolTip",
         "Compares the skeleton against known templates to automatically setup a Full-Body IK for "
         "feet and hands.")},
    {IkRigAssetSettingsCommand, Loc("IkRigEditor.Commands.AssetSettings", "Asset Settings"),
     Loc("IkRigEditor.Commands.AssetSettingsToolTip", "Show the settings for this IK Rig asset.")},
};

using Action = void (IkRigActions::*)() noexcept;

Delegate<void()> Run(const SharedPtr<IkRigActions>& actions, Action action) noexcept {
    return Delegate<void()>::CreateLambda(
        [weak = WeakPtr<IkRigActions>(actions), action]() noexcept {
            if (const SharedPtr<IkRigActions> self = weak.Lock()) {
                (self.Get()->*action)();
            }
        });
}

} // namespace ik_rig_commands

Result<void> DefineIkRigCommands(ui::CommandSet& set, Allocator& allocator) noexcept {
    const Text category(ik_rig_commands::CategoryText);
    for (const ik_rig_commands::CommandText& command : ik_rig_commands::Commands) {
        if (auto added =
                set.Add(command.id, Text(command.name), Text(command.description), {}, category);
            !added) {
            return added;
        }
    }

    if (auto defined = DefineIkRigHierarchyCommands(set, category); !defined) {
        return defined;
    }

    if (auto defined = DefineAnimationSkeletonCommands(set, IkRigEditorCommandDomain, category);
        !defined) {
        return defined;
    }

    return DefineAnimationPreviewCommands(set, IkRigEditorCommandDomain,
                                          AnimationPreviewKind::Timeline, category, allocator);
}

Result<SharedPtr<ui::CommandList>>
MakeIkRigCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                     const ui::BindingManager& bindings, const SharedPtr<IkRigActions>& actions,
                     const SharedPtr<IkRigPreview>& preview) noexcept {
    using namespace ik_rig_commands;
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!actions || !preview) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto list = MakeAnimationPreviewCommandList(
        allocator, set, bindings,
        {.domain = IkRigEditorCommandDomain,
         .kind = AnimationPreviewKind::Timeline,
         .applyMesh = {},
         .panel = WeakPtr<AnimationPreviewPanel>(preview->Panel()),
         .control = WeakPtr<AnimationPreviewControl>(SharedPtr<AnimationPreviewControl>(preview))});
    if (!list) {
        return list;
    }

    struct Edit {
        Guid id;
        Action action;
    };
    const Edit edits[] = {{IkRigAutoChainsCommand, &IkRigActions::CreateChains},
                          {IkRigAutoIkCommand, &IkRigActions::CreateIk}};
    const WeakPtr<IkRigActions> weak(actions);
    for (const Edit& edit : edits) {
        auto mapped = list.Value()->Map(
            edit.id, {.execute = Run(actions, edit.action),
                      .canExecute = Delegate<bool()>::CreateLambda([weak]() noexcept {
                          const SharedPtr<IkRigActions> self = weak.Lock();
                          return self && self->CanEdit();
                      })});
        if (!mapped) {
            return Made::Failure(mapped.Error());
        }
    }

    // 읽기만 하는 에셋에서도 미리 보기를 처음으로 돌린다.
    if (auto reset =
            list.Value()->Map(IkRigResetCommand, {.execute = Run(actions, &IkRigActions::Reset)});
        !reset) {
        return Made::Failure(reset.Error());
    }

    auto mapped = list.Value()->Map(IkRigAssetSettingsCommand,
                                    {.execute = Run(actions, &IkRigActions::ShowAsset),
                                     .isChecked = Delegate<bool()>::CreateLambda([weak]() noexcept {
                                         const SharedPtr<IkRigActions> self = weak.Lock();
                                         return self && self->IsAssetShown();
                                     })});
    return mapped ? Move(list) : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
