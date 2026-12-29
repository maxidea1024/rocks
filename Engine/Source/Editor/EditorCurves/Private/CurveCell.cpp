#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveCell.h"

#include "EditorCurvesLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MultipleNotice =
    Loc("CurveCell.Multiple", "Multiple Curves - unable to modify",
        {.note = "Shown instead of the curve when several objects are selected."});
constexpr TextLiteral MissingNotice =
    Loc("CurveCell.MissingAsset", "External curve is not available",
        {.note = "Shown instead of the curve when the external curve asset cannot be read."});

} // namespace

CurveCell::CurveCell(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                     SharedPtr<CurveBinding> binding) noexcept
    : Frame(allocator), allocator_(allocator), shaper_(Move(shaper)), binding_(Move(binding)) {
}

CurveCell::~CurveCell() noexcept {
    binding_->RemoveOnChanged(changed_);
}

Result<void> CurveCell::Initialize(const InspectorValueArgs& args) noexcept {
    if (pane_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 화면이 처음부터 이 행의 곡선에 맞춘다.
    if (auto shown = binding_->Show(args); !shown) {
        return shown;
    }

    fontSize_ = args.ui.fontSize;
    auto pane =
        SharedPtr<CurvePane>::TryMake(allocator_, allocator_, shaper_, args.ui.platform, binding_);
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    auto notice = ui::MakePlainLabel(allocator_, shaper_, MultipleNotice, fontSize_);
    if (!pane || !column) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    auto built = pane.Value()->Initialize({.fontSize = fontSize_});
    if (built) {
        built = column.Value()->TryAddSlot(pane.Value(), {});
    }

    if (built) {
        built = column.Value()->TryAddSlot(notice.Value(), {});
    }

    if (built) {
        built = SetStyleBrush(ui::StyleBrush::None());
    }

    if (built) {
        built = TryAddChild(column.Value());
    }

    if (!built) {
        return built;
    }

    auto changed = binding_->AddOnChanged(
        CurveBinding::ChangedHandler::CreateLambda([this]() noexcept { Follow(); }));
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    changed_ = changed.Value();
    pane_ = Move(pane.Value());
    notice_ = Move(notice.Value());
    Follow();
    return Result<void>::Success();
}

Result<void> CurveCell::Show(const InspectorValueArgs& args) noexcept {
    if (!pane_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shown = binding_->Show(args);
    // 화면이 다음 타이머까지 앞 곡선의 키로 답하지 않게 한다. 바뀐 것이 없으면 하는 일이 없다.
    pane_->View()->Refresh();
    return shown;
}

Result<void> CurveCell::Arrange(const ui::Geometry& geometry) noexcept {
    // 화면의 타이머보다 먼저 켠다. 따라간 값이 같은 프레임에 보인다.
    StartPolling();
    return Frame::Arrange(geometry);
}

void CurveCell::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self,
        Delegate<void(double)>::CreateLambda([this](double) noexcept { binding_->PollAsset(); }));
    if (!timer) {
        Log::Warning(LogEditorCurves, "The curve cell cannot follow its external curve ({Error})",
                     ErrorCodeName(timer.Error()));
        return;
    }

    poll_ = timer.Value();
}

void CurveCell::Follow() noexcept {
    const CurveDisplay display = binding_->Display();
    const bool shows = ShowsCurves(display);
    pane_->SetVisibility(shows ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    notice_->SetVisibility(shows ? ui::Visibility::Collapsed : ui::Visibility::Visible);
    if (shows || display == told_) {
        return;
    }

    const Text text(display == CurveDisplay::MissingAsset ? MissingNotice : MultipleNotice);
    if (auto bound = ui::BindPlainLabel(*notice_, shaper_, text, fontSize_); !bound) {
        Log::Warning(LogEditorCurves, "The curve notice could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
        return;
    }

    told_ = display;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
