#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendCommands.h"

#include "../Preview/AnimationPreviewCommandList.h"
#include "../Preview/AnimationPreviewCommands.h"
#include "../Preview/AnimationPreviewKind.h"
#include "../Preview/AnimationPreviewMeshBar.h"
#include "../Preview/AnimationSkeletonCommands.h"
#include "Preview/AnimationBlendPreview.h"

#include <EditorAnimation/AnimationBlendEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_blend_commands {

constexpr TextLiteral CategoryText =
    Loc("AnimationBlendEditor.Commands.Category", "Animation Blend Editor");

} // namespace animation_blend_commands

Result<void> DefineAnimationBlendCommands(ui::CommandSet& set, Allocator& allocator) noexcept {
    const Text category(animation_blend_commands::CategoryText);
    if (auto defined = DefineAnimationPreviewMeshCommand(
            set, AnimationBlendEditorApplyPreviewMeshCommand, category);
        !defined) {
        return defined;
    }

    if (auto defined =
            DefineAnimationSkeletonCommands(set, AnimationBlendEditorCommandDomain, category);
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
    if (!preview) {
        return Result<SharedPtr<ui::CommandList>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeAnimationPreviewCommandList(
        allocator, set, bindings,
        {.domain = AnimationBlendEditorCommandDomain,
         .kind = AnimationPreviewKind::Timeline,
         .applyMesh = AnimationBlendEditorApplyPreviewMeshCommand,
         .panel = WeakPtr<AnimationPreviewPanel>(preview->Panel()),
         .control = WeakPtr<AnimationPreviewControl>(SharedPtr<AnimationPreviewControl>(preview))});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
