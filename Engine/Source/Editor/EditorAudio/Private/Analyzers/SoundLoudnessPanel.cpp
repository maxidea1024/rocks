#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundLoudnessPanel.h"

#include "../EditorAudioLog.h"
#include "SoundAnalyzers.h"
#include "SoundLoudnessView.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Scrolling/ScrollView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral BarsToolTipText =
    Loc("SoundAnalyzers.LoudnessBarsToolTip",
        "M: momentary loudness of the last 400 ms. S: short term loudness of the last 3 seconds.");
constexpr TextLiteral IntegratedText = Loc("SoundAnalyzers.Integrated", "Integrated");
constexpr TextLiteral RangeText = Loc("SoundAnalyzers.LoudnessRange", "Range");
constexpr TextLiteral TruePeakText = Loc("SoundAnalyzers.TruePeak", "True Peak");
constexpr TextLiteral TimeText = Loc("SoundAnalyzers.MeasuredTime", "Time");
constexpr TextLiteral ResetText = Loc("SoundAnalyzers.ResetLoudness", "Reset");
constexpr TextLiteral ResetToolTipText =
    Loc("SoundAnalyzers.ResetLoudnessToolTip", "Measure the loudness again from now");
constexpr TextLiteral LoudnessValueText = Loc("SoundAnalyzers.LoudnessValue", "{Value} LUFS");
constexpr TextLiteral RangeValueText = Loc("SoundAnalyzers.LoudnessRangeValue", "{Value} LU");
constexpr TextLiteral TruePeakValueText = Loc("SoundAnalyzers.TruePeakValue", "{Value} dBTP");
constexpr TextLiteral TimeValueText = Loc("SoundAnalyzers.MeasuredTimeValue", "{Value} s");
constexpr TextLiteral NoValueText = Invariant("-");

// 값이 바뀌어도 막대의 폭이 흔들리지 않게 최소를 둔다. 글자가 길면 넓어진다.
constexpr float MinValuesWidth = 128.0f;
constexpr float RowGap = 4.0f;
constexpr float ValuesGap = 8.0f;
constexpr float Tenths = 10.0f;

} // namespace

SoundLoudnessPanel::SoundLoudnessPanel(Allocator& allocator) noexcept : allocator_(allocator) {
}

SoundLoudnessPanel::~SoundLoudnessPanel() noexcept = default;

Result<void> SoundLoudnessPanel::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                            const SharedPtr<SoundAnalyzers>& analyzers) noexcept {
    if (root_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper || !analyzers) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shaper_ = shaper;
    analyzers_ = analyzers;
    auto root = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto bars = SharedPtr<SoundLoudnessView>::TryMake(allocator_, allocator_, shaper,
                                                      SharedPtr<const SoundAnalyzers>(analyzers));
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto values = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto scroll = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_);
    if (!root || !bars || !box || !values || !scroll) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = bars.Value()->Initialize();
    if (ready) {
        ready = ui::SetTextToolTip(*bars.Value(), allocator_, shaper, Text(BarsToolTipText));
    }

    if (ready) {
        ready = AddRow(*values.Value(), IntegratedText, integrated_);
    }

    if (ready) {
        ready = AddRow(*values.Value(), RangeText, range_);
    }

    if (ready) {
        ready = AddRow(*values.Value(), TruePeakText, truePeak_);
    }

    if (ready) {
        ready = AddRow(*values.Value(), TimeText, time_);
    }

    if (ready) {
        ready = AddResetButton(*values.Value());
    }

    if (ready) {
        ready = box.Value()->SetSizeRange(
            Vec2(MinValuesWidth, 0.0f),
            Vec2(NumericLimits<float>::Max(), NumericLimits<float>::Max()));
    }

    if (ready) {
        ready = box.Value()->TryAddChild(values.Value());
    }

    // 최소 폭은 스크롤 안쪽에 둔다. 막대가 보여도 값이 바뀔 때 폭이 흔들리지 않는다.
    if (ready) {
        ready = scroll.Value()->TryAddChild(box.Value());
    }

    if (ready) {
        ready = root.Value()->TryAddSlot(bars.Value(), {.rule = ui::StackSizeRule::Fill});
    }

    if (ready) {
        ready = root.Value()->TryAddSlot(scroll.Value(), {.before = ValuesGap});
    }

    if (!ready) {
        return ready;
    }

    bars_ = Move(bars.Value());
    valuesScroll_ = Move(scroll.Value());
    root_ = Move(root.Value());
    return Result<void>::Success();
}

Result<void> SoundLoudnessPanel::AddRow(ui::VerticalStack& values, TextLiteral name,
                                        Row& row) noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    auto title = ui::MakePlainLabel(allocator_, shaper_, Text(name), ui::NormalFontSize);
    if (!title) {
        return Result<void>::Failure(title.Error());
    }

    auto value = ui::MakePlainLabel(allocator_, shaper_, Text(NoValueText), ui::NormalFontSize);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    value.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::ForegroundHover));
    auto added = line.Value()->TryAddSlot(title.Value(), {.rule = ui::StackSizeRule::Fill});
    if (added) {
        added = line.Value()->TryAddSlot(value.Value(), {.before = ValuesGap});
    }

    if (added) {
        added = values.TryAddSlot(line.Value(), {.after = RowGap});
    }

    if (added) {
        row.label = Move(value.Value());
    }

    return added;
}

Result<void> SoundLoudnessPanel::AddResetButton(ui::VerticalStack& values) noexcept {
    auto button = SharedPtr<ui::Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, Text(ResetText), ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    // 단추는 창보다 오래 살 수 있어 분석기를 함께 쥔다.
    auto ready = button.Value()->Construct(
        {.content = label.Value(),
         .horizontalAlignment = ui::StackAlignment::Center,
         .verticalAlignment = ui::StackAlignment::Center,
         .onClicked = Delegate<void()>::CreateLambda(
             [analyzers = analyzers_]() noexcept { analyzers->RestartLoudness(); })});
    if (ready) {
        ready = ui::SetTextToolTip(*button.Value(), allocator_, shaper_, Text(ResetToolTipText));
    }

    if (ready) {
        ready = values.TryAddSlot(button.Value(),
                                  {.before = RowGap, .alignment = ui::StackAlignment::End});
    }

    if (ready) {
        reset_ = Move(button.Value());
    }

    return ready;
}

Result<void> SoundLoudnessPanel::Show(Row& row, TextLiteral pattern,
                                      const Optional<float>& value) noexcept {
    const Optional<int32> shown =
        value ? Optional<int32>(static_cast<int32>(math::Round(*value * Tenths)))
              : Optional<int32>();
    if (shown == row.shown) {
        return Result<void>::Success();
    }

    auto bound = ui::BindPlainLabel(
        *row.label, shaper_,
        shown ? Text::Format(Text(pattern), {{"Value", static_cast<float>(*shown) / Tenths}})
              : Text(NoValueText),
        ui::NormalFontSize);
    if (bound) {
        row.shown = shown;
    }

    return bound;
}

void SoundLoudnessPanel::Update(float target, float truePeakLimit) noexcept {
    if (!root_) {
        return;
    }

    bars_->SetTarget(target);
    bars_->Refresh();
    const SoundLoudness& loudness = analyzers_->Loudness();
    const SoundLoudnessValues& values = loudness.Values();
    truePeak_.label->SetColor(ui::ColorRef::FromTheme(
        values.truePeak && *values.truePeak > truePeakLimit ? ui::ThemeSlot::Error
                                                            : ui::ThemeSlot::ForegroundHover));
    if (shownRevision_ == loudness.Revision()) {
        return;
    }

    shownRevision_ = loudness.Revision();
    Result<void> shown = Show(integrated_, LoudnessValueText, values.integrated);
    if (shown) {
        shown = Show(range_, RangeValueText, values.range);
    }

    if (shown) {
        shown = Show(truePeak_, TruePeakValueText, values.truePeak);
    }

    if (shown) {
        // 초 아래는 적지 않는다.
        const float seconds = math::Floor(values.measuredSeconds);
        shown = Show(time_, TimeValueText,
                     values.measuredSeconds > 0.0f ? Optional<float>(seconds) : Optional<float>());
    }

    if (!shown && !failureNoted_) {
        failureNoted_ = true;
        Log::Warning(LogEditorAudio, "The measured loudness could not be written ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
