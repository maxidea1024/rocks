#include "CurveDetailsPanel.h"

#include "../EditorMeshLog.h"
#include "../Skeleton/SkeletonState.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace curve_details_panel_file {

namespace {

// UE SDetailsView의 빈 글이다.
constexpr TextLiteral NoSelectionText =
    Loc("SkeletalMeshEditor.Details.NoSelection", "Select an object to view details.");
constexpr StringView GridViewId = "CurveDetails";

void WarnDetails(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The curve details could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace curve_details_panel_file

using namespace curve_details_panel_file;

CurveDetailsPanel::CurveDetailsPanel(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

CurveDetailsPanel::~CurveDetailsPanel() noexcept {
    Disconnect();
    // 격자가 원본보다 먼저 사라져야 한다.
    if (grid_) {
        (void)RemoveChild(*grid_);
        grid_.Reset();
    }
}

Result<void> CurveDetailsPanel::Initialize(Args&& args) noexcept {
    if (grid_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.state || !args.edits || !args.skeleton || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto rows = SharedPtr<CurveInfoRows>::TryMake(
        allocator_, allocator_,
        CurveInfoRows::Args{
            .state = args.state,
            .edits = Move(args.edits),
            .skeleton = Move(args.skeleton),
            .shaper = args.shaper,
            .platform = args.platform,
            .onValuesShown = Delegate<void()>::CreateRaw(this, &CurveDetailsPanel::UpdateStates)});
    auto grid =
        SharedPtr<ui::PropertyGrid>::TryMake(allocator_, allocator_, args.shaper, args.platform);
    auto message =
        ui::MakePlainLabel(allocator_, args.shaper, Text(NoSelectionText), ui::NormalFontSize);
    if (!rows || !grid || !message) {
        return Result<void>::Failure(!rows ? rows.Error() : !grid ? grid.Error() : message.Error());
    }

    rows_ = Move(rows.Value());
    (void)rows_->Sync();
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
    auto curves = state_->OnCurvesChanged().TryAddRaw(this, &CurveDetailsPanel::Sync);
    auto picked = state_->OnPicked().TryAddRaw(this, &CurveDetailsPanel::Sync);
    if (!curves || !picked) {
        return Result<void>::Failure(!curves ? curves.Error() : picked.Error());
    }

    ShowContent();
    return Result<void>::Success();
}

void CurveDetailsPanel::Disconnect() noexcept {
    if (rows_) {
        rows_->Release();
    }

    if (state_) {
        (void)state_->OnCurvesChanged().RemoveAll(this);
        (void)state_->OnPicked().RemoveAll(this);
        state_.Reset();
        // 놓은 뒤에도 화면에 남을 수 있는 행을 비운다.
        WarnDetails(grid_->Refresh(), "be cleared");
    }
}

ui::PropertyGrid* CurveDetailsPanel::Grid() const noexcept {
    return grid_.Get();
}

bool CurveDetailsPanel::IsGridShown() const noexcept {
    return grid_ && grid_->GetVisibility() == ui::Visibility::Visible;
}

void CurveDetailsPanel::Sync() noexcept {
    if (rows_->Sync()) {
        WarnDetails(grid_->Refresh(), "be rebuilt");
        ShowContent();
    } else {
        rows_->ShowValues();
    }
}

void CurveDetailsPanel::UpdateStates() noexcept {
    if (grid_) {
        WarnDetails(grid_->UpdateItemStates(), "update its rows");
    }
}

void CurveDetailsPanel::ShowContent() noexcept {
    const bool shown = rows_->RootCount() > 0;
    grid_->SetVisibility(shown ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    message_->SetVisibility(shown ? ui::Visibility::Collapsed : ui::Visibility::Visible);
}

Vec2 CurveDetailsPanel::ComputeDesiredSize(float) const noexcept {
    return grid_ ? grid_->GetDesiredSize() : Vec2{};
}

Result<void> CurveDetailsPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!grid_ || !message_) {
        return Result<void>::Success();
    }

    if (IsGridShown()) {
        return grid_->ArrangeIfNeeded(
            geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    // 안내 글은 가운데에 둔다(소켓 세부와 같다).
    const Vec2 size = message_->GetDesiredSize();
    return message_->ArrangeIfNeeded(geometry.MakeChild(
        size, {1, 0, 0, 1, (geometry.size.x - size.x) * 0.5f, (geometry.size.y - size.y) * 0.5f},
        {}, {}));
}

} // namespace rocks::editor
