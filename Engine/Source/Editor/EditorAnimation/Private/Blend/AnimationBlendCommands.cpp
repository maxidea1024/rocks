#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendCommands.h"

#include "../Preview/AnimationPreviewCommands.h"
#include "../Preview/AnimationPreviewKind.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "Preview/AnimationBlendPreview.h"

#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_blend_commands {

constexpr TextLiteral CategoryText =
    Loc("AnimationBlendEditor.Commands.Category", "Animation Blend Editor");

// 명령 목록은 셋을 참조로만 쥔다. 목록이 사는 동안 셋도 살게 함께 둔다.
struct OwnedList {
    OwnedList(Allocator& allocator, const SharedPtr<ui::CommandSet>& commandSet,
              const ui::BindingManager& bindings) noexcept
        : set(commandSet), list(allocator, *commandSet, bindings) {
    }

    SharedPtr<ui::CommandSet> set;
    ui::CommandList list;
};

} // namespace animation_blend_commands

Result<void> DefineAnimationBlendCommands(ui::CommandSet& set, Allocator& allocator) noexcept {
    const Text category(animation_blend_commands::CategoryText);
    if (auto defined = DefineAnimationPreviewMeshCommand(
            set, AnimationBlendEditorApplyPreviewMeshCommand, category);
        !defined) {
        return defined;
    }

    return DefineAnimationPreviewCommands(set, AnimationBlendEditorCommandDomain,
                                          AnimationPreviewKind::Timeline, category, allocator);
}

Result<SharedPtr<ui::CommandList>>
MakeAnimationBlendCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                              const ui::BindingManager& bindings,
                              const SharedPtr<AnimationBlendPreview>& preview) noexcept {
    using namespace animation_blend_commands;
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!set || !preview) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto owned = SharedPtr<OwnedList>::TryMake(allocator, allocator, set, bindings);
    if (!owned) {
        return Made::Failure(owned.Error());
    }

    ui::CommandList& list = owned.Value()->list;
    Result<void> mapped =
        MapAnimationPreviewMeshCommand(list, AnimationBlendEditorApplyPreviewMeshCommand,
                                       WeakPtr<AnimationPreviewPanel>(preview->Panel()));
    if (mapped) {
        mapped = MapAnimationPreviewCommands(
            list, AnimationBlendEditorCommandDomain, AnimationPreviewKind::Timeline,
            WeakPtr<AnimationPreviewControl>(SharedPtr<AnimationPreviewControl>(preview)));
    }

    return mapped ? Made::Success(SharedPtr<ui::CommandList>(owned.Value(), &list))
                  : Made::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
