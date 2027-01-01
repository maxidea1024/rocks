#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationRelatedAssets.h"

#include "../SelfCheckAssets.h"
#include "AnimationPreviewPanel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks::editor {

Result<SharedPtr<RelatedAssetBar>>
MakeAnimationRelatedAssets(Allocator& allocator, const AssetEditorArgs& editor,
                           RelatedAssetHistory* history,
                           const SharedPtr<AnimationPreviewPanel>& panel) noexcept {
    using Made = Result<SharedPtr<RelatedAssetBar>>;
    if (!panel) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    const AssetDetailsArgs& details = editor.details;
    if (history == nullptr || details.assets == nullptr || details.kinds == nullptr) {
        return Made::Success({});
    }

    auto subject = Delegate<RelatedAssetSubject()>::TryCreateLambda(
        allocator, [panel]() noexcept { return panel->RelatedSubject(); });
    if (!subject) {
        return Made::Failure(subject.Error());
    }

    return RelatedAssetBar::Make(allocator, {.packages = &details.assets->Packages(),
                                             .types = &details.assets->Types(),
                                             .kinds = details.kinds,
                                             .history = history,
                                             .browsing = details.browsing,
                                             .shaper = details.shaper,
                                             .subject = Move(subject.Value())});
}

bool CheckAnimationRelatedAssets(const SharedPtr<RelatedAssetBar>& bar,
                                 const SharedPtr<AnimationPreviewPanel>& panel,
                                 RelatedAssetKind own, StringView editor) noexcept {
    bool passed = true;
    ExpectSelfCheck(bar && panel, editor, "the window has its related assets", passed);
    if (!passed) {
        return false;
    }

    bar->Refresh();
    const RelatedAssetSubject subject = panel->RelatedSubject();
    const ui::CheckBox* const button = bar->OpenButton(own);
    ExpectSelfCheck(button != nullptr && button->GetState() == ui::CheckState::Checked, editor,
                    "the button of the edited asset is pressed", passed);
    ExpectSelfCheck(subject.skeleton.IsNull() ||
                        bar->OpenButton(RelatedAssetKind::Skeleton) != nullptr,
                    editor, "the skeleton has its button", passed);
    ExpectSelfCheck(subject.previewMesh.IsNull() ||
                        bar->OpenButton(RelatedAssetKind::SkeletalMesh) != nullptr,
                    editor, "the shown mesh has its button", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
