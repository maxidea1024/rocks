#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletonBoneDetailsPanel.h"

#include "../EditorMeshLog.h"
#include "SkeletonBonePose.h"
#include "SkeletonState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <SkeletonView/SkeletonSelection.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::editor {

namespace skeleton_bone_details_panel_file {

namespace {

constexpr StringView GridViewId = "SkeletonBoneDetails";

void WarnDetails(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The bone details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_bone_details_panel_file

using namespace skeleton_bone_details_panel_file;

SkeletonBoneDetailsPanel::SkeletonBoneDetailsPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

SkeletonBoneDetailsPanel::~SkeletonBoneDetailsPanel() noexcept {
    Disconnect();
    // 격자가 원본보다 먼저 사라져야 한다.
    if (grid_) {
        (void)RemoveChild(*grid_);
        grid_.Reset();
    }
}

Result<void> SkeletonBoneDetailsPanel::Initialize(Args&& args) noexcept {
    if (grid_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.pose || !args.source || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto rows = SharedPtr<SkeletonBoneRows>::TryMake(
        allocator_, allocator_,
        SkeletonBoneRows::Args{.state = args.state,
                               .pose = args.pose,
                               .source = Move(args.source),
                               .shaper = args.shaper,
                               .platform = args.platform,
                               .onValuesShown = Delegate<void()>::CreateRaw(
                                   this, &SkeletonBoneDetailsPanel::UpdateStates),
                               .onStructureChanged = Delegate<void()>::CreateRaw(
                                   this, &SkeletonBoneDetailsPanel::Rebuild)});
    auto grid =
        SharedPtr<ui::PropertyGrid>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    if (!rows || !grid) {
        return Result<void>::Failure(!rows ? rows.Error() : grid.Error());
    }

    rows_ = Move(rows.Value());
    (void)rows_->SyncBones();
    if (auto ready = grid.Value()->Initialize({.source = rows_.Get(), .viewId = GridViewId});
        !ready) {
        return ready;
    }

    if (auto added = TryAddChild(grid.Value()); !added) {
        return added;
    }

    grid_ = Move(grid.Value());
    // 여기서부터 실패하면 소멸자가 건 것을 푼다.
    state_ = Move(args.state);
    pose_ = Move(args.pose);
    auto model = state_->OnModelChanged().TryAddRaw(this, &SkeletonBoneDetailsPanel::Sync);
    auto picked = state_->Selection().OnChanged().TryAddRaw(this, &SkeletonBoneDetailsPanel::Sync);
    auto read = state_->OnAssetsRead().TryAddRaw(this, &SkeletonBoneDetailsPanel::HandleAssetsRead);
    auto posed = pose_->OnChanged().TryAddRaw(this, &SkeletonBoneDetailsPanel::ShowPose);
    if (!model || !picked || !read || !posed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void SkeletonBoneDetailsPanel::Disconnect() noexcept {
    // 놓은 자세의 알림이 비운 행으로 오지 않게 먼저 끊는다.
    const bool connected = static_cast<bool>(state_);
    if (connected) {
        (void)state_->OnModelChanged().RemoveAll(this);
        (void)state_->Selection().OnChanged().RemoveAll(this);
        (void)state_->OnAssetsRead().RemoveAll(this);
        (void)pose_->OnChanged().RemoveAll(this);
        state_.Reset();
        pose_.Reset();
    }

    if (rows_) {
        rows_->Release();
    }

    if (connected) {
        // 놓은 뒤에도 화면에 남을 수 있는 행을 비운다.
        Rebuild();
    }
}

ui::PropertyGrid* SkeletonBoneDetailsPanel::Grid() const noexcept {
    return grid_.Get();
}

void SkeletonBoneDetailsPanel::ShowPose() noexcept {
    if (rows_) {
        rows_->ShowValues();
    }
}

void SkeletonBoneDetailsPanel::Sync() noexcept {
    if (rows_->SyncBones()) {
        Rebuild();
    } else {
        rows_->ShowValues();
    }
}

void SkeletonBoneDetailsPanel::HandleAssetsRead() noexcept {
    rows_->OnAssetsRead();
}

void SkeletonBoneDetailsPanel::Rebuild() noexcept {
    if (grid_) {
        WarnDetails(grid_->Refresh(), "be rebuilt");
    }
}

void SkeletonBoneDetailsPanel::UpdateStates() noexcept {
    if (grid_) {
        WarnDetails(grid_->UpdateItemStates(), "update its rows");
    }
}

Vec2 SkeletonBoneDetailsPanel::ComputeDesiredSize(float) const noexcept {
    return grid_ ? grid_->GetDesiredSize() : Vec2{};
}

Result<void> SkeletonBoneDetailsPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return grid_ ? grid_->ArrangeIfNeeded(
                       geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                 : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
