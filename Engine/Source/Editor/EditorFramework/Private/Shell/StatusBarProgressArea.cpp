#include "StatusBarProgressArea.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Popups/MenuAnchor.h>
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
// 펼침 목록과 상태 표시줄 사이 틈이다(붙으면 한 덩어리로 보인다).
constexpr float StatusBarProgressListGap = 2.0f;

// 영역 단추의 모양이다(UE "SimpleComboButton" — 바탕 없는 콤보). 두 줄이 상태 표시줄 높이에 들게
// 세로 여백을 없애고, 영역의 좌우 여백을 단추 여백에 더한다(바탕이 없어 보이는 자리가 같다).
ui::ComboBoxStyle AreaComboStyle(float sidePadding) noexcept {
    ui::ComboBoxStyle style = ui::DefaultSimpleComboBoxStyle();
    for (Vec4* padding :
         {&style.comboButton.button.normalPadding, &style.comboButton.button.pressedPadding}) {
        padding->x += sidePadding;
        padding->z += sidePadding;
        padding->y = 0.0f;
        padding->w = 0.0f;
    }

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

    auto anchor = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto root = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!anchor || !root) {
        return Result<void>::Failure(!anchor ? anchor.Error() : root.Error());
    }

    StatusBarProgressLine line;
    Result<void> added = line.Build(allocator_, shaper_, metrics.barHeight);
    if (added) {
        StatusBarProgressArea* self = this;
        added = anchor.Value()->Construct({.content = line.Root(),
                                           .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                               [self]() noexcept { return self->MakeList(); }),
                                           .placement = ui::MenuPlacement::AboveRight});
    }

    if (added) {
        anchor.Value()->SetMenuOffset(Vec2{0.0f, -StatusBarProgressListGap});
    }

    if (added) {
        added = anchor.Value()->SetComboStyle(AreaComboStyle(metrics.spacing));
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
    line_ = Move(line);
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
    line_.Show(shown, summary.marquee, summary.fraction);
    root_->SetVisibility(ui::Visibility::Visible);
}

bool StatusBarProgressArea::IsShown() const noexcept {
    return root_ && root_->GetVisibility() == ui::Visibility::Visible;
}

StringView StatusBarProgressArea::ShownText() const noexcept {
    return line_.ShownText();
}

float StatusBarProgressArea::BarValue() const noexcept {
    return line_.BarValue();
}

} // namespace rocks::editor
