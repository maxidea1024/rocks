#include "StatusBarProgressLine.h"

#include "../Progress/ProgressDisplayModel.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

namespace status_bar_progress_line_file {

// 끝낸 비율이다(UE FText::AsPercent).
constexpr TextLiteral PercentFormatText =
    Loc("Shell.Progress.PercentFormat", "{Fraction, number, percent}",
        {.note = "Part of a task done, for example 25%."});
// 정수 백분율을 서식 인자(비율)로 되돌리는 배수다.
constexpr double PercentScale = 100.0;
// UE SStatusBarProgressWidget의 여백이다: 글 위 3과 아래 2, 막대와 퍼센트 사이 4.
constexpr float TextTop = 3.0f;
constexpr float TextBottom = 2.0f;
constexpr float PercentGap = 4.0f;

void Bind(ui::TextLabel& label, const SharedPtr<ui::TextShaper>& shaper,
          const Text& text) noexcept {
    if (auto bound = label.BindText(ui::BlankIfEmpty(text), shaper, ui::FontStyle{}); !bound) {
        Log::Warning(LogEditorFramework,
                     "The status bar progress text could not be shown ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

} // namespace status_bar_progress_line_file

} // namespace

using namespace status_bar_progress_line_file;

Text ProgressPercentText(float fraction) noexcept {
    return PercentFormatText.Format({{"Fraction", WholeProgressPercent(fraction) / PercentScale}});
}

Result<void> StatusBarProgressLine::Build(Allocator& allocator,
                                          const SharedPtr<ui::TextShaper>& shaper,
                                          float barHeight) noexcept {
    if (!shaper || !(barHeight > 0.0f)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = ui::MakeStyledLabel(allocator, shaper, ui::BlankIfEmpty(Text{}), ui::FontStyle{});
    auto percent =
        ui::MakeStyledLabel(allocator, shaper, ui::BlankIfEmpty(Text{}), ui::FontStyle{});
    if (!label || !percent) {
        return Result<void>::Failure(!label ? label.Error() : percent.Error());
    }

    auto bar = SharedPtr<ui::ProgressBar>::TryMake(allocator, allocator);
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(allocator, allocator);
    if (!bar || !column || !row) {
        return Result<void>::Failure(!bar ? bar.Error() : !column ? column.Error() : row.Error());
    }

    // 긴 글은 말줄임하고 툴팁에 다 보인다.
    Result<void> built =
        ui::EnableEllipsis(*label.Value(), allocator, shaper, ui::FontStyle{}.size);
    if (built) {
        built = label.Value()->SetFullTextToolTip(true);
    }

    if (built) {
        built = bar.Value()->Construct(ui::ProgressBar::Args{.desiredSize = Vec2{0.0f, barHeight}});
    }

    if (built) {
        built = column.Value()->TryAddSlot(label.Value(), {.before = TextTop});
    }

    if (built) {
        built = column.Value()->TryAddSlot(bar.Value(), {.before = TextBottom});
    }

    if (built) {
        ui::StackSlot slot = ui::Fill(1);
        slot.alignment = ui::StackAlignment::Center;
        built = row.Value()->TryAddSlot(column.Value(), slot);
    }

    if (built) {
        built = row.Value()->TryAddSlot(
            percent.Value(), {.before = PercentGap, .alignment = ui::StackAlignment::Center});
    }

    if (!built) {
        return built;
    }

    shaper_ = shaper;
    label_ = label.Value();
    percent_ = percent.Value();
    bar_ = bar.Value();
    root_ = row.Value();
    return built;
}

void StatusBarProgressLine::Show(const Text& text, bool marquee, float fraction) noexcept {
    if (!root_) {
        return;
    }

    Bind(*label_, shaper_, text);
    marquee_ = marquee;
    bar_->SetMarquee(marquee);
    // 정해진 비율만 퍼센트를 보인다(모르는 작업에 0%는 틀린 값이다).
    percent_->SetVisibility(marquee ? ui::Visibility::Collapsed
                                    : ui::Visibility::SelfHitTestInvisible);
    if (!marquee) {
        (void)bar_->SetValue(fraction);
        Bind(*percent_, shaper_, ProgressPercentText(fraction));
    }
}

StringView StatusBarProgressLine::ShownText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

float StatusBarProgressLine::BarValue() const noexcept {
    return bar_ ? bar_->GetValue() : 0.0f;
}

} // namespace rocks::editor
