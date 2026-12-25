#include "StatusBarProgressArea.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/Styles/ActionButtonStyle.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 미완 작업이 둘 이상일 때 글 서식이다(Docs/Design/RocksStrata 28장 STD100 — UE SStatusBar
// "ProgressBarLabel").
constexpr TextLiteral ProgressMoreFormatText =
    Loc("Shell.Progress.MoreFormat", "{Task} (+{Count} more)",
        {.note = "Status bar: the latest task and how many other tasks run."});
// 그 서식의 인자 이름이다.
constexpr StringView MoreTaskArgument = "Task";
constexpr StringView MoreCountArgument = "Count";
// 영역 안 글과 막대의 몫이다(글이 더 넓다 — "+N more"가 잘리지 않게).
constexpr float StatusBarProgressTextShare = 2.0f;
constexpr float StatusBarProgressBarShare = 1.0f;
// 펼침 목록과 상태 표시줄 사이 틈이다(붙으면 한 덩어리로 보인다).
constexpr float StatusBarProgressListGap = 2.0f;

// 영역 단추 모양이다(UE "SimpleComboButton" — 바탕 없는 콤보). 상태 표시줄이 한 줄이라 세로 여백을
// 없애 영역이 나타나도 줄 높이가 그대로다.
ui::ButtonStyle AreaButtonStyle() noexcept {
    ui::ButtonStyle style = ui::DefaultActionButtonStyle(ui::ActionButtonKind::Simple, true).button;
    style.normalPadding = Vec4{style.normalPadding.x, 0.0f, style.normalPadding.z, 0.0f};
    style.pressedPadding = Vec4{style.pressedPadding.x, 0.0f, style.pressedPadding.z, 0.0f};
    return style;
}

} // namespace

StatusBarProgressArea::StatusBarProgressArea(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), shaper_(Move(shaper)) {
}

Result<void> StatusBarProgressArea::Build(const StatusBarProgressMetrics& metrics,
                                          const StatusBarProgressListStyle& listStyle,
                                          const Text& cancelText) noexcept {
    if (!shaper_ || !(metrics.width > 0.0f) || !(metrics.barHeight > 0.0f) ||
        !(metrics.spacing >= 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label =
        ui::MakeStyledLabel(allocator_, shaper_, ui::BlankIfEmpty(Text{}), ui::FontStyle{});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto anchor = SharedPtr<ui::MenuAnchor>::TryMake(allocator_, allocator_);
    auto root = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!bar || !row || !anchor || !root) {
        const ErrorCode error = !bar      ? bar.Error()
                                : !row    ? row.Error()
                                : !anchor ? anchor.Error()
                                          : root.Error();
        return Result<void>::Failure(error);
    }

    if (auto built = bar.Value()->Construct(
            ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, metrics.barHeight}});
        !built) {
        return built;
    }

    // 글은 남은 폭을 나눠 쓰고 넘치면 잘린다. 막대는 줄 가운데다.
    auto marker = ui::MakeEllipsisMarker(allocator_, shaper_, ui::FontStyle{}.size);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    label.Value()->SetEllipsisMarker(marker.Value());
    label.Value()->SetOverflow(ui::TextOverflow::End);
    label.Value()->SetClipToBounds(true);
    Result<void> added = label.Value()->SetFullTextToolTip(true);
    if (added) {
        ui::StackSlot textSlot = ui::Fill(StatusBarProgressTextShare);
        textSlot.alignment = ui::StackAlignment::Center;
        added = row.Value()->TryAddSlot(label.Value(), textSlot);
    }

    if (added) {
        ui::StackSlot barSlot = ui::Fill(StatusBarProgressBarShare);
        barSlot.before = metrics.spacing;
        barSlot.alignment = ui::StackAlignment::Center;
        added = row.Value()->TryAddSlot(bar.Value(), barSlot);
    }

    if (added) {
        StatusBarProgressArea* self = this;
        added = anchor.Value()->Construct(
            ui::MenuAnchor::Args{.content = row.Value(),
                                 .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                     [self]() noexcept { return self->MakeList(); }),
                                 .placement = ui::MenuPlacement::AboveRight});
    }

    if (added) {
        anchor.Value()->SetMenuOffset(Vec2{0.0f, -StatusBarProgressListGap});
    }

    if (added) {
        added = anchor.Value()->SetStyle(AreaButtonStyle());
    }

    if (added) {
        added = root.Value()->TryAddChild(anchor.Value());
    }

    if (added) {
        added = root.Value()->SetWidthOverride(metrics.width);
    }

    if (!added) {
        return added;
    }

    root.Value()->SetVisibility(ui::Visibility::Collapsed);
    listStyle_ = listStyle;
    cancelText_ = cancelText.Clone();
    label_ = label.Value();
    bar_ = bar.Value();
    anchor_ = anchor.Value();
    root_ = root.Value();
    return Result<void>::Success();
}

SharedPtr<ui::SizeBox> StatusBarProgressArea::Root() const noexcept {
    return root_;
}

void StatusBarProgressArea::SetTaskSource(TaskSource&& rows,
                                          StatusBarProgressList::CancelAction&& onCancel) noexcept {
    rows_ = Move(rows);
    onCancel_ = Move(onCancel);
}

void StatusBarProgressArea::ClearTaskSource() noexcept {
    CloseList();
    rows_ = TaskSource{};
    onCancel_ = StatusBarProgressList::CancelAction{};
}

void StatusBarProgressArea::UpdateList(Span<const BackgroundTaskRow> rows) noexcept {
    StatusBarProgressList* list = OpenedList();
    if (list == nullptr) {
        return;
    }

    if (rows.Size() == 0) {
        CloseList();
        return;
    }

    list->Update(rows);
}

Result<void> StatusBarProgressArea::OpenList() noexcept {
    if (!anchor_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return anchor_->Open();
}

void StatusBarProgressArea::CloseList() noexcept {
    if (anchor_) {
        anchor_->Close();
    }
}

StatusBarProgressList* StatusBarProgressArea::OpenedList() const noexcept {
    return anchor_ && anchor_->IsOpen() ? list_.Get() : nullptr;
}

Result<SharedPtr<ui::Element>> StatusBarProgressArea::MakeList() noexcept {
    StatusBarProgressArea* self = this;
    auto list = SharedPtr<StatusBarProgressList>::TryMake(
        allocator_, allocator_, shaper_, listStyle_, cancelText_,
        StatusBarProgressList::CancelAction::CreateLambda(
            [self](ProgressTaskId id) noexcept { self->onCancel_.ExecuteIfBound(id); }));
    if (!list) {
        return Result<SharedPtr<ui::Element>>::Failure(list.Error());
    }

    auto root = list.Value()->Build();
    if (!root) {
        Log::Warning(LogEditorFramework, "The progress list could not be built ({Error})",
                     ErrorCodeName(root.Error()));
        return root;
    }

    if (rows_.IsBound()) {
        list.Value()->Update(rows_.Execute());
    }

    list_ = list.Value();
    return root;
}

void StatusBarProgressArea::Apply(const StatusBarProgressSummary& summary) noexcept {
    if (!root_) {
        return;
    }

    if (!summary.visible || !summary.message.IsValid()) {
        CloseList();
        root_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    Text shown = summary.moreCount == 0
                     ? summary.message.Clone()
                     : ProgressMoreFormatText.Format(
                           {{MoreTaskArgument, summary.message},
                            {MoreCountArgument, static_cast<int64>(summary.moreCount)}});
    if (auto bound = label_->BindText(ui::BlankIfEmpty(shown), shaper_, ui::FontStyle{}); !bound) {
        Log::Warning(LogEditorFramework,
                     "The status bar progress text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }

    marquee_ = summary.marquee;
    bar_->SetMarquee(summary.marquee);
    if (!summary.marquee) {
        (void)bar_->SetValue(summary.fraction);
    }

    root_->SetVisibility(ui::Visibility::Visible);
}

bool StatusBarProgressArea::IsShown() const noexcept {
    return root_ && root_->GetVisibility() == ui::Visibility::Visible;
}

StringView StatusBarProgressArea::ShownText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

float StatusBarProgressArea::BarValue() const noexcept {
    return bar_ ? bar_->GetValue() : 0.0f;
}

} // namespace rocks::editor
