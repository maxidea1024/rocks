#include "StatusBarProgressArea.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 미완 작업이 둘 이상일 때 글 서식 인자 이름이다(ShellText::ProgressMoreFormat).
constexpr StringView MoreTaskArgument = "Task";
constexpr StringView MoreCountArgument = "Count";
// 영역 안 글과 막대의 몫이다(글이 더 넓다 — "+N more"가 잘리지 않게).
constexpr float StatusBarProgressTextShare = 2.0f;
constexpr float StatusBarProgressBarShare = 1.0f;

} // namespace

StatusBarProgressArea::StatusBarProgressArea(SharedPtr<ui::TextShaper> shaper) noexcept
    : shaper_(Move(shaper)) {
}

Result<void> StatusBarProgressArea::Build(Allocator& allocator,
                                          const StatusBarProgressMetrics& metrics) noexcept {
    if (!shaper_ || !(metrics.width > 0.0f) || !(metrics.barHeight > 0.0f) ||
        !(metrics.spacing >= 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakeStyledLabel(allocator, shaper_, ui::BlankIfEmpty(Text{}), ui::FontStyle{});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    auto root = SharedPtr<ui::SizeBox>::TryMake(allocator, allocator);
    if (!bar || !row || !root) {
        return Result<void>::Failure(!bar ? bar.Error() : !row ? row.Error() : root.Error());
    }

    if (auto built = bar.Value()->Construct(
            ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, metrics.barHeight}});
        !built) {
        return built;
    }

    // 글은 남은 폭을 나눠 쓰고 넘치면 잘린다. 막대는 줄 가운데다.
    auto marker = shaper_->ShapeEllipsis(allocator, ui::FontStyle{}.size);
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    label.Value()->SetEllipsisMarker(marker.Value());
    label.Value()->SetOverflow(ui::TextOverflow::End);
    label.Value()->SetClipToBounds(true);
    Result<void> added = label.Value()->SetFullTextToolTip(true);
    if (added) {
        added = row.Value()->TryAddSlot(label.Value(), ui::Fill(StatusBarProgressTextShare));
    }

    if (added) {
        ui::StackSlot barSlot = ui::Fill(StatusBarProgressBarShare);
        barSlot.before = metrics.spacing;
        barSlot.alignment = ui::StackAlignment::Center;
        added = row.Value()->TryAddSlot(bar.Value(), barSlot);
    }

    if (added) {
        added = root.Value()->TryAddChild(row.Value());
    }

    if (added) {
        added = root.Value()->SetWidthOverride(metrics.width);
    }

    if (!added) {
        return added;
    }

    root.Value()->SetVisibility(ui::Visibility::Collapsed);
    label_ = label.Value();
    bar_ = bar.Value();
    root_ = root.Value();
    return Result<void>::Success();
}

SharedPtr<ui::SizeBox> StatusBarProgressArea::Root() const noexcept {
    return root_;
}

void StatusBarProgressArea::Apply(const StatusBarProgressSummary& summary,
                                  const Text& moreFormat) noexcept {
    if (!root_) {
        return;
    }

    if (!summary.visible || !summary.message.IsValid()) {
        root_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    Text shown = summary.moreCount == 0 || !moreFormat.IsValid()
                     ? summary.message.Clone()
                     : Text::Format(moreFormat,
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
