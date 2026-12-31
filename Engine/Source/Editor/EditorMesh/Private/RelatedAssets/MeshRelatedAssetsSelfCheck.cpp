#include "MeshRelatedAssets.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../EditorMeshLog.h"
#include "../MeshEditorWindow.h"
#include "../Skeleton/MeshSkeletonTools.h"
#include "../Skeleton/SkeletonEditing.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <SkeletonView/RelatedAssetBar.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>

namespace rocks::editor {

namespace mesh_related_assets_self_check_file {

namespace {

constexpr StringView RelatedAssetsCaptureName = "SkeletalMeshRelatedAssets.ppm";
constexpr StringView RelatedAssetsMenuCaptureName = "SkeletalMeshRelatedAssetsMenu.ppm";
constexpr StringView SelfCheckProfileName = "RocksSelfCheckRelated";

bool Expect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Related assets self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 스켈레톤을 고친 동안의 줄을 찍는다.
void CaptureUnsaved(const RelatedAssetBar& bar, SkeletonEditing& editing,
                    const PanelSelfCheckContext& context, bool& passed) noexcept {
    const auto made =
        editing.CreateBlendProfile(SelfCheckProfileName, BoneBlendProfileMode::WeightFactor);
    if (!Expect(made.IsOk(), "the skeleton is edited", passed)) {
        return;
    }

    Expect(context.drawFrames.Execute() && bar.ShowsUnsaved(RelatedAssetKind::Skeleton),
           "the skeleton shows its unsaved mark", passed);
    Expect(context.capture.Execute(RelatedAssetsCaptureName),
           "the capture of the related assets is written", passed);
}

} // namespace

} // namespace mesh_related_assets_self_check_file

bool CheckMeshRelatedAssets(MeshEditorWindow& window, TransactionHistory& history,
                            const PanelSelfCheckContext& context) noexcept {
    using namespace mesh_related_assets_self_check_file;

    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    bool passed = true;
    const SharedPtr<RelatedAssetBar> bar = window.RelatedAssets();
    if (!Expect(static_cast<bool>(bar), "the window has its related assets", passed) ||
        !Expect(context.drawFrames.Execute() &&
                    bar->OpenButton(RelatedAssetKind::SkeletalMesh) != nullptr &&
                    bar->OpenButton(RelatedAssetKind::Skeleton) != nullptr,
                "the skeleton and the mesh have their buttons", passed)) {
        return false;
    }

    Expect(bar->OpenButton(RelatedAssetKind::SkeletalMesh)->GetState() == ui::CheckState::Checked,
           "the button of the edited mesh is pressed", passed);
    const MeshSkeletonTools* const tools = window.Skeleton();
    if (tools != nullptr && tools->Editing()->CanEdit(SkeletonItemKind::Bone)) {
        const usize records = history.UndoCount();
        CaptureUnsaved(*bar, *tools->Editing(), context, passed);
        while (history.UndoCount() > records) {
            if (!Expect(history.Undo().IsOk(), "the skeleton is undone", passed)) {
                break;
            }
        }
    } else {
        Log::Info(LogEditorMesh, "Related assets self check: the skeleton is read-only; the "
                                 "unsaved mark is not checked");
    }

    // 셸이 같은 스켈레톤을 쓰는 메시의 사본을 만들어 둔 창에만 메뉴가 있다.
    ui::ComboButton* const menu = bar->MenuButton(RelatedAssetKind::SkeletalMesh);
    if (menu != nullptr) {
        Expect(menu->Open().IsOk() && context.drawFrames.Execute() && menu->IsOpen() &&
                   context.capture.Execute(RelatedAssetsMenuCaptureName),
               "the capture of the related assets menu is written", passed);
        menu->Close();
    }

    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
