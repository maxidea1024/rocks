#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationSkeletonCommands.h"

#include "AnimationPreviewPanel.h"
#include "AnimationPreviewSkeleton.h"

#include <Core/Move.h>
#include <Localization/Text.h>
#include <SkeletonView/SkeletonViewCommands.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace animation_skeleton_commands {

constexpr SkeletonViewCommandRange RangeOf(uint64 domain) noexcept {
    return {.domain = domain, .first = AnimationSkeletonFirstCommand};
}

class PanelSkeletonView final : public SkeletonViewFinder {
public:
    explicit PanelSkeletonView(const WeakPtr<AnimationPreviewPanel>& panel) noexcept
        : panel_(panel) {
    }

    SkeletonViewControl* Find() const noexcept override {
        const SharedPtr<AnimationPreviewPanel> panel = panel_.Lock();
        return panel ? panel->Skeleton() : nullptr;
    }

private:
    WeakPtr<AnimationPreviewPanel> panel_;
};

Result<SharedPtr<const SkeletonViewFinder>> MakeFinder(const WeakPtr<AnimationPreviewPanel>& panel,
                                                       Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const SkeletonViewFinder>>;
    auto finder = SharedPtr<PanelSkeletonView>::TryMake(allocator, panel);
    return finder ? Made::Success(SharedPtr<const SkeletonViewFinder>(Move(finder.Value())))
                  : Made::Failure(finder.Error());
}

} // namespace animation_skeleton_commands

Result<void> DefineAnimationSkeletonCommands(ui::CommandSet& set, uint64 domain,
                                             const Text& category) noexcept {
    return DefineSkeletonViewCommands(set, animation_skeleton_commands::RangeOf(domain), category);
}

Result<void> MapAnimationSkeletonCommands(ui::CommandList& list, uint64 domain,
                                          const WeakPtr<AnimationPreviewPanel>& panel,
                                          Allocator& allocator) noexcept {
    using namespace animation_skeleton_commands;
    const auto finder = MakeFinder(panel, allocator);
    return finder ? MapSkeletonViewCommands(list, RangeOf(domain), finder.Value())
                  : Result<void>::Failure(finder.Error());
}

Result<void> AddAnimationSkeletonMenu(ui::MenuBuilder& menu,
                                      const SharedPtr<ui::CommandList>& commands, uint64 domain,
                                      const WeakPtr<AnimationPreviewPanel>& panel,
                                      Allocator& allocator) noexcept {
    using namespace animation_skeleton_commands;
    const auto finder = MakeFinder(panel, allocator);
    if (!finder) {
        return Result<void>::Failure(finder.Error());
    }

    AddSkeletonViewMenu(menu, commands, RangeOf(domain), finder.Value(), allocator);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
