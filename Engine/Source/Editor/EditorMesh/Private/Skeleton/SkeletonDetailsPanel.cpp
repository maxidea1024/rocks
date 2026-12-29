#include "SkeletonDetailsPanel.h"

#include "../EditorMeshLog.h"
#include "SkeletonEditing.h"
#include "SkeletonState.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonSelection.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace skeleton_details_panel_file {

namespace {

// UE SDetailsView의 빈 글이다.
constexpr TextLiteral NoSelectionText =
    Loc("SkeletalMeshEditor.Details.NoSelection", "Select an object to view details.");
constexpr StringView GridViewId = "SkeletalMeshDetails";

void WarnDetails(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The skeletal mesh details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_details_panel_file

using namespace skeleton_details_panel_file;

SkeletonDetailsPanel::SkeletonDetailsPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

SkeletonDetailsPanel::~SkeletonDetailsPanel() noexcept {
    Disconnect();
    // 격자가 원본보다 먼저 사라져야 한다.
    if (grid_) {
        (void)RemoveChild(*grid_);
        grid_.Reset();
    }
}

Result<void> SkeletonDetailsPanel::Initialize(Args&& args) noexcept {
    if (grid_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.editing || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const SharedPtr<ui::TextShaper> shaper = args.shaper;
    auto rows = SharedPtr<SkeletonSocketRows>::TryMake(
        allocator_, allocator_,
        SkeletonSocketRows::Args{.state = args.state,
                                 .editing = args.editing,
                                 .shaper = shaper,
                                 .platform = args.platform,
                                 .onValuesShown = Delegate<void()>::CreateRaw(
                                     this, &SkeletonDetailsPanel::UpdateStates)});
    auto grid = SharedPtr<ui::PropertyGrid>::TryMake(allocator_, allocator_, shaper, args.platform);
    auto message =
        ui::MakePlainLabel(allocator_, shaper, Text(NoSelectionText), ui::NormalFontSize);
    if (!rows || !grid || !message) {
        return Result<void>::Failure(!rows ? rows.Error() : !grid ? grid.Error() : message.Error());
    }

    rows_ = Move(rows.Value());
    (void)rows_->SyncSockets();
    if (auto ready = grid.Value()->Initialize({.source = rows_.Get(), .viewId = GridViewId});
        !ready) {
        return ready;
    }

    if (auto added = TryAddChild(grid.Value()); !added) {
        return added;
    }

    grid_ = Move(grid.Value());
    message_ = Move(message.Value());
    message_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    if (auto added = TryAddChild(message_); !added) {
        return added;
    }

    // 여기서부터 실패하면 소멸자가 건 것을 푼다.
    state_ = Move(args.state);
    // LOD의 본이나 소켓 거르기만 바뀌면 값은 그대로다.
    auto assets = state_->OnAssetsRead().TryAddRaw(this, &SkeletonDetailsPanel::HandleAssetsRead);
    auto selection = state_->Selection().OnChanged().TryAddRaw(this, &SkeletonDetailsPanel::Sync);
    auto preview =
        state_->OnPreviewChanged().TryAddRaw(this, &SkeletonDetailsPanel::HandlePreviewChanged);
    if (!assets || !selection || !preview) {
        return Result<void>::Failure(!assets      ? assets.Error()
                                     : !selection ? selection.Error()
                                                  : preview.Error());
    }

    ShowContent();
    return Result<void>::Success();
}

void SkeletonDetailsPanel::Disconnect() noexcept {
    if (rows_) {
        rows_->Release();
    }

    if (state_) {
        (void)state_->OnAssetsRead().RemoveAll(this);
        (void)state_->Selection().OnChanged().RemoveAll(this);
        (void)state_->OnPreviewChanged().RemoveAll(this);
        state_.Reset();
    }
}

ui::PropertyGrid* SkeletonDetailsPanel::Grid() const noexcept {
    return grid_.Get();
}

bool SkeletonDetailsPanel::IsGridShown() const noexcept {
    return grid_ && grid_->GetVisibility() == ui::Visibility::Visible;
}

void SkeletonDetailsPanel::Sync() noexcept {
    if (rows_->SyncSockets()) {
        WarnDetails(grid_->Refresh(), "be rebuilt");
        ShowContent();
    } else {
        rows_->ShowValues();
    }
}

void SkeletonDetailsPanel::HandleAssetsRead() noexcept {
    rows_->OnAssetsRead();
    Sync();
}

void SkeletonDetailsPanel::HandlePreviewChanged() noexcept {
    rows_->ShowValues();
}

void SkeletonDetailsPanel::UpdateStates() noexcept {
    if (grid_) {
        WarnDetails(grid_->UpdateItemStates(), "update its rows");
    }
}

void SkeletonDetailsPanel::ShowContent() noexcept {
    const bool shown = rows_->RootCount() > 0;
    grid_->SetVisibility(shown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    message_->SetVisibility(shown ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

Vec2 SkeletonDetailsPanel::ComputeDesiredSize(float) const noexcept {
    return grid_ ? grid_->GetDesiredSize() : Vec2{};
}

Result<void> SkeletonDetailsPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!grid_ || !message_) {
        return Result<void>::Success();
    }

    if (IsGridShown()) {
        return grid_->ArrangeIfNeeded(
            geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    // 안내 글은 가운데에 둔다(Inspector와 같다).
    const Vec2 size = message_->GetDesiredSize();
    return message_->ArrangeIfNeeded(geometry.MakeChild(
        size, {1, 0, 0, 1, (geometry.size.x - size.x) * 0.5f, (geometry.size.y - size.y) * 0.5f},
        {}, {}));
}

} // namespace rocks::editor
