#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationPreviewMeshPicker.h"

#include "../EditorAnimationLog.h"
#include "AnimationPreview.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_preview_mesh_picker {

constexpr TextLiteral MissingText =
    Loc("AnimationPreview.Mesh.Missing", "The preview mesh of this asset no longer exists");
constexpr TextLiteral NotMeshText = Loc("AnimationPreview.Mesh.NotSkeletalMesh",
                                        "The preview mesh of this asset is not a skeletal mesh");
constexpr TextLiteral OtherSkeletonText = Loc(
    "AnimationPreview.Mesh.OtherSkeleton", "The preview mesh of this asset uses another skeleton");

} // namespace animation_preview_mesh_picker

AnimationPreviewMeshPicker::AnimationPreviewMeshPicker(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

Result<void> AnimationPreviewMeshPicker::Start(Args&& args) noexcept {
    if (args.assets == nullptr || args.preview == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    return Result<void>::Success();
}

void AnimationPreviewMeshPicker::Stop() noexcept {
    args_ = {};
}

void AnimationPreviewMeshPicker::Update(AssetId skeleton, AssetId own) noexcept {
    if (args_.assets == nullptr) {
        return;
    }

    const uint64 revision = args_.assets->Revision();
    const bool isOwnChanged = args_.anySkeleton && !(own == own_);
    const bool isChanged = isOwnChanged || !(skeleton == skeleton_);
    if (!isChanged && state_ != AnimationPreviewMeshChoice::Waiting &&
        revision == revision_ && ShownGeneration() == generation_) {
        return;
    }

    skeleton_ = skeleton;
    own_ = own;
    revision_ = revision;
    // 색인이 바뀌어도 보던 메시를 쓸 수 있으면 둔다.
    if (isChanged || state_ == AnimationPreviewMeshChoice::Waiting || !IsShownUsable()) {
        Find(own);
    }

    generation_ = ShownGeneration();
}

void AnimationPreviewMeshPicker::Find(AssetId own) noexcept {
    if (skeleton_.IsNull() && !args_.anySkeleton) {
        state_ = AnimationPreviewMeshChoice::NoSkeleton;
        (void)Show({});
        return;
    }

    auto found = Pick(own);
    if (!found && found.Error() == ErrorCode::NotReady) {
        // 색인이 생기면 다시 고른다.
        state_ = AnimationPreviewMeshChoice::Waiting;
        return;
    }

    if (!found) {
        Log::Error(LogEditorAnimation,
                   "The preview meshes of the skeleton {Skeleton} could not be listed ({Error})",
                   skeleton_, ErrorCodeName(found.Error()));
        state_ = AnimationPreviewMeshChoice::NoMesh;
        (void)Show({});
        return;
    }

    const AnimationPreviewMeshPick pick = found.Value();
    Report(own, pick.issue);
    state_ = pick.mesh.IsNull() ? AnimationPreviewMeshChoice::NoMesh
                                : AnimationPreviewMeshChoice::Chosen;
    if (auto shown = Show(pick.mesh); !shown) {
        Log::Error(LogEditorAnimation, "The preview mesh {Mesh} could not be shown ({Error})",
                   pick.mesh, ErrorCodeName(shown.Error()));
    }
}

Result<AnimationPreviewMeshPick> AnimationPreviewMeshPicker::Pick(AssetId own) const noexcept {
    using Picked = Result<AnimationPreviewMeshPick>;
    EditorPackageSet& packages = args_.assets->Packages();
    if (!args_.anySkeleton) {
        return AnimationPreviewMeshes::Find(packages, skeleton_, own, allocator_);
    }

    if (own.IsNull()) {
        return Picked::Success({});
    }

    const auto checked = AnimationPreviewMeshes::CheckMesh(packages, own);
    if (!checked) {
        return Picked::Failure(checked.Error());
    }

    const bool isUsable = checked.Value() == AnimationPreviewMeshIssue::None;
    return Picked::Success({.mesh = isUsable ? own : AssetId{}, .issue = checked.Value()});
}

bool AnimationPreviewMeshPicker::IsShownUsable() const noexcept {
    return state_ == AnimationPreviewMeshChoice::Chosen && CanShow(shown_);
}

bool AnimationPreviewMeshPicker::CanShow(AssetId mesh) const noexcept {
    if (args_.assets == nullptr || mesh.IsNull() || (skeleton_.IsNull() && !args_.anySkeleton)) {
        return false;
    }

    EditorPackageSet& packages = args_.assets->Packages();
    const auto checked = args_.anySkeleton
                             ? AnimationPreviewMeshes::CheckMesh(packages, mesh)
                             : AnimationPreviewMeshes::Check(packages, skeleton_, mesh);
    return checked && checked.Value() == AnimationPreviewMeshIssue::None;
}

Result<void> AnimationPreviewMeshPicker::Choose(AssetId mesh) noexcept {
    if (!CanShow(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (mesh == shown_) {
        return Result<void>::Success();
    }

    auto shown = Show(mesh);
    if (shown) {
        state_ = AnimationPreviewMeshChoice::Chosen;
        generation_ = ShownGeneration();
    }

    return shown;
}

Result<void> AnimationPreviewMeshPicker::Show(AssetId mesh) noexcept {
    if (args_.preview->HasScene()) {
        if (auto shown = args_.preview->ShowMesh(mesh); !shown) {
            return shown;
        }
    }

    shown_ = mesh;
    return Result<void>::Success();
}

void AnimationPreviewMeshPicker::Report(AssetId own, AnimationPreviewMeshIssue issue) noexcept {
    using namespace animation_preview_mesh_picker;
    if (reported_ == own && reportedIssue_ == issue) {
        return;
    }

    reported_ = own;
    reportedIssue_ = issue;
    switch (issue) {
    case AnimationPreviewMeshIssue::None:
        break;
    case AnimationPreviewMeshIssue::Missing:
        args_.notify.ExecuteIfBound(Text(MissingText));
        break;
    case AnimationPreviewMeshIssue::NotSkeletalMesh:
        args_.notify.ExecuteIfBound(Text(NotMeshText));
        break;
    case AnimationPreviewMeshIssue::OtherSkeleton:
        args_.notify.ExecuteIfBound(Text(OtherSkeletonText));
        break;
    }
}

uint64 AnimationPreviewMeshPicker::ShownGeneration() const noexcept {
    const EditorPackageInfo* const package =
        shown_.IsNull() ? nullptr : args_.assets->Packages().Find(shown_);
    return package != nullptr ? package->generation : 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
