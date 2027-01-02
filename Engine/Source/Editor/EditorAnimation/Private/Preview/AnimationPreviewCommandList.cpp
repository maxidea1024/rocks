#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewCommandList.h"

#include "AnimationPreviewCommands.h"
#include "AnimationPreviewControl.h"
#include "AnimationPreviewMeshBar.h"
#include "AnimationPreviewPanel.h"
#include "AnimationSkeletonCommands.h"

#include <Core/Move.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

namespace animation_preview_command_list {

// 명령 목록은 셋을 참조로만 쥔다. 목록이 사는 동안 셋도 살게 함께 둔다.
struct OwnedList {
    OwnedList(Allocator& allocator, const SharedPtr<ui::CommandSet>& commandSet,
              const ui::BindingManager& bindings) noexcept
        : set(commandSet), list(allocator, *commandSet, bindings) {
    }

    SharedPtr<ui::CommandSet> set;
    ui::CommandList list;
};

} // namespace animation_preview_command_list

Result<SharedPtr<ui::CommandList>>
MakeOwnedCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                     const ui::BindingManager& bindings) noexcept {
    using Made = Result<SharedPtr<ui::CommandList>>;
    if (!set) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    auto owned = SharedPtr<animation_preview_command_list::OwnedList>::TryMake(allocator, allocator,
                                                                               set, bindings);
    return owned ? Made::Success(SharedPtr<ui::CommandList>(owned.Value(), &owned.Value()->list))
                 : Made::Failure(owned.Error());
}

Result<SharedPtr<ui::CommandList>>
MakeAnimationPreviewCommandList(Allocator& allocator, const SharedPtr<ui::CommandSet>& set,
                                const ui::BindingManager& bindings,
                                const AnimationPreviewCommandListDesc& desc) noexcept {
    auto made = MakeOwnedCommandList(allocator, set, bindings);
    if (!made) {
        return made;
    }

    ui::CommandList& list = *made.Value();
    Result<void> mapped = Result<void>::Success();
    if (!(desc.applyMesh == Guid{})) {
        mapped = MapAnimationPreviewMeshCommand(list, desc.applyMesh, desc.panel);
    }

    if (mapped) {
        mapped = MapAnimationPreviewCommands(list, desc.domain, desc.kind, desc.control);
    }

    if (mapped) {
        mapped = MapAnimationSkeletonCommands(list, desc.domain, desc.panel, allocator);
    }

    return mapped ? Move(made) : Result<SharedPtr<ui::CommandList>>::Failure(mapped.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
