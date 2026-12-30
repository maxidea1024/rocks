#include "AnimationSkeletonTreeTab.h"

#include <Core/Move.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_skeleton_tree_tab {

constexpr TextLiteral TitleText = Loc("AnimationPreview.SkeletonTree.Title", "Skeleton Tree");

} // namespace animation_skeleton_tree_tab

AnimationSkeletonTreeTab::AnimationSkeletonTreeTab(Allocator& allocator,
                                                   AnimationSkeletonTreePanel::Args&& args) noexcept
    : allocator_(allocator), args_(Move(args)) {
}

AnimationSkeletonTreeTab::~AnimationSkeletonTreeTab() noexcept {
    Release();
}

void AnimationSkeletonTreeTab::Release() noexcept {
    if (isReleased_) {
        return;
    }

    isReleased_ = true;
    // 남은 요소가 가리킬 수 있어 패널은 창이 부서질 때까지 쥔다.
    if (panel_) {
        panel_->Release();
    }

    args_ = {};
}

Result<SharedPtr<ui::Element>> AnimationSkeletonTreeTab::Content() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (isReleased_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    if (!panel_) {
        auto panel = SharedPtr<AnimationSkeletonTreePanel>::TryMake(allocator_, allocator_);
        if (!panel) {
            return Made::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize(
                {.preview = args_.preview, .shaper = args_.shaper, .platform = args_.platform});
            !ready) {
            return Made::Failure(ready.Error());
        }

        panel_ = Move(panel.Value());
    }

    return Made::Success(panel_);
}

Result<SharedPtr<AnimationSkeletonTreeTab>>
AddAnimationSkeletonTreeTab(Allocator& allocator, ui::DockManager& area, StringView id,
                            const AssetEditorArgs& editor,
                            const SharedPtr<AnimationPreviewPanel>& panel) noexcept {
    using namespace animation_skeleton_tree_tab;
    using Added = Result<SharedPtr<AnimationSkeletonTreeTab>>;
    if (!panel || panel->Skeleton() == nullptr) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    const SharedPtr<ui::TextShaper>& shaper = editor.details.shaper;
    auto tab = SharedPtr<AnimationSkeletonTreeTab>::TryMake(
        allocator, allocator,
        AnimationSkeletonTreePanel::Args{
            .preview = panel,
            .shaper = shaper,
            .platform = {.readClipboardText = &platform::ReadClipboardText,
                         .writeClipboardText = &platform::WriteClipboardText}});
    if (!tab) {
        return tab;
    }

    auto spawner = ui::DockTabSpawner::TryCreateLambda(
        allocator,
        [tab = tab.Value(), shaper](Allocator& memory) noexcept -> Result<ui::DockTabViews> {
            auto header = ui::MakeDockTabLabel(memory, shaper, Text(TitleText));
            auto content = tab->Content();
            if (!header || !content) {
                return Result<ui::DockTabViews>::Failure(!header ? header.Error()
                                                                 : content.Error());
            }

            return Result<ui::DockTabViews>::Success(
                {.header = SharedPtr<ui::Element>(header.Value()), .content = content.Value()});
        });
    if (!spawner) {
        return Added::Failure(spawner.Error());
    }

    Result<void> ready = area.RegisterSpawner(id, Text(TitleText), {}, ui::DockRole::Panel, true,
                                              true, Move(spawner.Value()));
    ready = ready ? area.SetTabIcon(id, panel_icons::SkeletonTree) : Move(ready);
    return ready ? Move(tab) : Added::Failure(ready.Error());
}

} // namespace rocks::editor
