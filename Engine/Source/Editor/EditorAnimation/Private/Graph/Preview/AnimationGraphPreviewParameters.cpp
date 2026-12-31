#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPreviewParameters.h"

#include "../../EditorAnimationLog.h"
#include "AnimationGraphPreview.h"
#include "AnimationGraphPreviewRows.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace animation_graph_preview_parameters {

constexpr StringView GridViewId = "AnimationGraphPreviewParameters";

void WarnGrid(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorAnimation, "The preview parameters could not {Action} ({Error})",
                     action, ErrorCodeName(result.Error()));
    }
}

} // namespace animation_graph_preview_parameters

AnimationGraphPreviewParameters::AnimationGraphPreviewParameters(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

AnimationGraphPreviewParameters::~AnimationGraphPreviewParameters() noexcept {
    Release();
    // 격자가 원본보다 먼저 사라져야 한다.
    if (grid_) {
        (void)RemoveChild(*grid_);
        grid_.Reset();
    }
}

Result<void> AnimationGraphPreviewParameters::Initialize(Args&& args) noexcept {
    if (grid_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.preview || args.names == nullptr || !args.ui.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto grid = SharedPtr<ui::PropertyGrid>::TryMake(allocator_, allocator_, args.ui.shaper,
                                                     args.ui.platform);
    auto rows = SharedPtr<AnimationGraphPreviewRows>::TryMake(
        allocator_, allocator_,
        AnimationGraphPreviewRows::Args{
            .preview = args.preview, .names = args.names, .ui = args.ui});
    if (!grid || !rows) {
        return Result<void>::Failure(!grid ? grid.Error() : rows.Error());
    }

    rows_ = Move(rows.Value());
    (void)rows_->Sync();
    if (auto ready = grid.Value()->Initialize(
            {.source = rows_.Get(), .viewId = animation_graph_preview_parameters::GridViewId});
        !ready) {
        return ready;
    }

    if (auto added = TryAddChild(grid.Value()); !added) {
        return added;
    }

    grid_ = Move(grid.Value());
    preview_ = Move(args.preview);
    seen_ = Look();
    return Result<void>::Success();
}

AnimationGraphPreviewParameters::Seen AnimationGraphPreviewParameters::Look() const noexcept {
    const bool isFollowing = preview_->IsFollowing();
    const bool showsPlayed =
        (isFollowing || rows_->HasPins()) && ui::Application::Find(*this) != nullptr;
    const AnimationGraphPreviewOuter::Content* const outer = preview_->ShownOuter();
    return {.values = preview_->Values().Revision(),
            .reads = preview_->Tree().ReadCount(),
            .outerValues = outer != nullptr ? outer->values.Revision() : 0,
            .outerReads = outer != nullptr ? outer->tree.ReadCount() : 0,
            .advances = showsPlayed ? preview_->AdvanceCount() : 0,
            .request = rows_->RequestRevision(),
            .canRequest = rows_->CanRequest(),
            .isFollowing = isFollowing};
}

bool AnimationGraphPreviewParameters::NeedsUpdate() const noexcept {
    return preview_ && (rows_->NeedsSync() || !(Look() == seen_));
}

void AnimationGraphPreviewParameters::Update() noexcept {
    using namespace animation_graph_preview_parameters;
    if (!NeedsUpdate()) {
        return;
    }

    if (rows_->Sync()) {
        WarnGrid(grid_->Refresh(), "be shown");
        seen_ = Look();
        return;
    }

    const Seen now = Look();
    // 핀의 값만 바뀐 프레임에는 줄의 상태가 그대로다.
    const bool isStateSame = now.values == seen_.values && now.request == seen_.request &&
                             now.outerValues == seen_.outerValues &&
                             now.isFollowing == seen_.isFollowing;
    seen_ = now;
    rows_->ShowValues();
    if (!isStateSame) {
        WarnGrid(grid_->UpdateItemStates(), "update its rows");
    }
}

void AnimationGraphPreviewParameters::Release() noexcept {
    if (!preview_) {
        return;
    }

    preview_.Reset();
    rows_->Release();
    // 놓은 뒤에도 화면에 남을 수 있는 줄을 비운다.
    animation_graph_preview_parameters::WarnGrid(grid_->Refresh(), "be cleared");
}

Vec2 AnimationGraphPreviewParameters::ComputeDesiredSize(float) const noexcept {
    return grid_ ? grid_->GetDesiredSize() : Vec2{};
}

Result<void> AnimationGraphPreviewParameters::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return grid_ ? grid_->ArrangeIfNeeded(
                       geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
