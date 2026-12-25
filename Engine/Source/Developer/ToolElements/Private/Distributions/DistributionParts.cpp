#include "../Colors/SwatchButtonStyle.h"
#include "../Curves/CurveFieldValue.h"
#include "DistributionParts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Distributions/DistributionCustomContent.h>
#include <ToolElements/Distributions/DistributionValueBox.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 분포 값 칸이 방식마다 보이는 칸을 만든다(Docs/Design/UiToolkit 53.12.7절의 표).

namespace rocks::ui {

namespace {

constexpr LogCategory LogDistributionParts{"ToolElements.Distributions"};
constexpr uint32 DistributionColorChannels = 3;

constexpr TextLiteral DistributionMinimumText = Loc("ToolElements.DistributionValueBox.Min", "Min",
                                                    {.note = "Label: lower end of a value range."});
constexpr TextLiteral DistributionMaximumText = Loc("ToolElements.DistributionValueBox.Max", "Max",
                                                    {.note = "Label: upper end of a value range."});
constexpr TextLiteral DistributionEditCurveText =
    Loc("ToolElements.DistributionValueBox.EditCurve", "Edit Curve",
        {.note = "Tooltip of a small curve preview; clicking it opens the curve editor."});
constexpr TextLiteral DistributionEditChannelText =
    Loc("ToolElements.DistributionValueBox.EditChannelCurve", "Edit Curve: {Channel}",
        {.note = "Tooltip of a small curve preview; Channel is a name such as X or Red."});

// 활성 "ColorPicker" 항목이다(색 단추와 같은 테두리를 쓴다).
const ColorPickerStyle& PreviewLook(const UiHostServices* host) noexcept {
    const ColorPickerStyle* found =
        host != nullptr ? host->FindStyle<ColorPickerStyle>(ColorPickerStyleName) : nullptr;
    return found != nullptr ? *found : DefaultColorPickerStyle();
}

} // namespace

Result<UniquePtr<DistributionParts>>
DistributionValueBox::MakeParts(const DistributionMode& mode) noexcept {
    using Made = Result<UniquePtr<DistributionParts>>;
    auto made = UniquePtr<DistributionParts>::TryMake(allocator_);
    if (!made) {
        return made;
    }

    DistributionParts& parts = *made.Value();
    const bool color = mode.layout == DistributionLayout::Color;
    if (color && source_->ChannelCount() < DistributionColorChannels) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    if (mode.form == DistributionForm::Custom) {
        if (args_.custom == nullptr) {
            return Made::Failure(ErrorCode::Unsupported);
        }

        auto content = args_.custom->MakeContent(mode.custom);
        if (!content || !content.Value()) {
            return Made::Failure(content ? ErrorCode::InvalidArgument : content.Error());
        }

        parts.content = content.Value();
        return made;
    }

    if (mode.form == DistributionForm::Curve && color) {
        auto added = AddGradient(parts);
        return added ? Move(made) : Made::Failure(added.Error());
    }

    const bool range = mode.form == DistributionForm::Range;
    if (range && mode.layout == DistributionLayout::PerChannel) {
        auto grid = SharedPtr<Grid>::TryMake(allocator_, allocator_);
        if (!grid) {
            return Made::Failure(grid.Error());
        }

        parts.grid = grid.Value();
        parts.content = parts.grid;
        if (auto filled = parts.grid->SetColumnFill(1, 1); !filled) {
            return Made::Failure(filled.Error());
        }
    } else {
        auto stack = SharedPtr<StackPanel>::TryMake(allocator_, allocator_,
                                                    mode.form == DistributionForm::Curve
                                                        ? StackDirection::Vertical
                                                        : StackDirection::Horizontal);
        if (!stack) {
            return Made::Failure(stack.Error());
        }

        parts.stack = stack.Value();
        parts.content = parts.stack;
    }

    auto added = mode.form == DistributionForm::Curve ? AddPreviews(parts)
                                                      : AddEnd(parts, DistributionEnd::Minimum);
    if (added && range) {
        added = AddEnd(parts, DistributionEnd::Maximum);
    }

    return added ? Move(made) : Made::Failure(added.Error());
}

Result<void> DistributionValueBox::AddEnd(DistributionParts& parts, DistributionEnd end) noexcept {
    const usize at = static_cast<usize>(end);
    auto field = shownMode_.layout == DistributionLayout::Color ? MakeColor(parts, end)
                 : StoredChannels() > 1                         ? MakeVector(parts, end)
                                                                : MakeNumber(parts, end);
    if (!field) {
        return Result<void>::Failure(field.Error());
    }

    parts.ends[at] = field.Value();
    field.Value()->SetEnabled(!shownReadOnly_);
    if (shownMode_.form != DistributionForm::Range) {
        return parts.stack->TryAddSlot(field.Value(), Fill(1));
    }

    auto label = MakePlainLabel(allocator_, shaper_,
                                end == DistributionEnd::Minimum ? Text(DistributionMinimumText)
                                                                : Text(DistributionMaximumText),
                                args_.fontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    parts.labels[at] = label.Value();
    if (parts.grid) {
        const auto row = static_cast<uint32>(at);
        auto added = parts.grid->TryAddSlot(
            label.Value(), {.column = 0, .row = row, .vertical = StackAlignment::Center});
        return added ? parts.grid->TryAddSlot(field.Value(), {.column = 1, .row = row})
                     : Move(added);
    }

    auto added = parts.stack->TryAddSlot(label.Value(), {.alignment = StackAlignment::Center});
    return added ? parts.stack->TryAddSlot(field.Value(), Fill(1)) : Move(added);
}

Result<void> DistributionValueBox::SetUpField(NumericEntryBox& field) const noexcept {
    auto ready = field.SetSliderRange({}, {});
    if (ready) {
        ready = field.SetValueRange(args_.minimum, args_.maximum);
    }

    if (ready) {
        ready = field.SetDelta(args_.delta);
    }

    if (ready) {
        ready = field.SetFractionalDigits(0, CurveFieldDigits);
    }

    return ready ? field.SetUnits(args_.units) : Move(ready);
}

Result<SharedPtr<Element>> DistributionValueBox::MakeNumber(DistributionParts& parts,
                                                            DistributionEnd end) noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto made = SharedPtr<NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    NumericEntryBox& field = *made.Value();
    auto ready = field.Initialize(args_.fontSize, true);
    if (ready) {
        ready = SetUpField(field);
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    field.SetOnDragBegin(
        Delegate<void()>::CreateLambda([this, end]() noexcept { BeginLive(end); }));
    field.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [this](double value) noexcept { WriteLive(0, value); }));
    field.SetOnDragEnd(
        Delegate<void(double)>::CreateLambda([this](double) noexcept { FinishLive(true); }));
    field.SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this, end](double value, SpinCommitReason) noexcept { CommitNumber(0, end, value); }));
    parts.numbers[static_cast<usize>(end)] = made.Value();
    return Made::Success(SharedPtr<Element>(made.Value()));
}

Result<SharedPtr<Element>> DistributionValueBox::MakeVector(DistributionParts& parts,
                                                            DistributionEnd end) noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto made = SharedPtr<VectorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!made) {
        return Made::Failure(made.Error());
    }

    VectorInputBox& vector = *made.Value();
    const uint32 channels = StoredChannels();
    auto ready = vector.Initialize(
        args_.fontSize, {.componentCount = channels, .allowSpin = true, .colorAxisLabels = true});
    for (uint32 channel = 0; ready && channel < channels; ++channel) {
        ready = vector.SetComponentName(channel, source_->ChannelName(channel));
        if (ready) {
            ready = vector.SetComponentColor(channel, source_->ChannelColor(channel));
        }

        if (ready) {
            ready = SetUpField(*vector.Entry(channel));
        }
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    vector.SetOnDragBegin(
        Delegate<void(uint32)>::CreateLambda([this, end](uint32) noexcept { BeginLive(end); }));
    vector.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 channel, double value) noexcept { WriteLive(channel, value); }));
    vector.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32, double) noexcept { FinishLive(true); }));
    vector.SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [this, end](uint32 channel, double value, SpinCommitReason) noexcept {
            CommitNumber(channel, end, value);
        }));
    parts.vectors[static_cast<usize>(end)] = made.Value();
    return Made::Success(SharedPtr<Element>(made.Value()));
}

Result<SharedPtr<Element>> DistributionValueBox::MakeColor(DistributionParts& parts,
                                                           DistributionEnd end) noexcept {
    using Made = Result<SharedPtr<Element>>;
    auto made = SharedPtr<ColorPickerButton>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto ready =
        made ? made.Value()->Initialize(args_.fontSize) : Result<void>::Failure(made.Error());
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    ColorPickerButton& button = *made.Value();
    button.SetUseAlpha(StoredChannels() > DistributionColorChannels);
    button.SetThemeStore(args_.themes);
    button.SetOnColorCommitted(Delegate<void(LinearColor)>::CreateLambda(
        [this, end](LinearColor color) noexcept { WriteColor(end, color); }));
    button.SetOnCancelled(Delegate<void(LinearColor)>::CreateLambda(
        [this](LinearColor) noexcept { FinishLive(false); }));
    button.SetOnClosed(Delegate<void()>::CreateLambda([this]() noexcept { FinishLive(true); }));
    parts.colors[static_cast<usize>(end)] = made.Value();
    return Made::Success(SharedPtr<Element>(made.Value()));
}

Result<void> DistributionValueBox::AddPreviews(DistributionParts& parts) noexcept {
    const uint32 channels = StoredChannels();
    for (uint32 channel = 0; channel < channels; ++channel) {
        auto preview = SharedPtr<CurvePreview>::TryMake(allocator_, allocator_);
        auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
        if (!preview || !button) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        preview.Value()->SetSource(&source_->Curve(channel));
        const Text& name = source_->ChannelName(channel);
        const Text tip = channels == 1 || name.IsEmpty()
                             ? Text(DistributionEditCurveText)
                             : DistributionEditChannelText.Format({{"Channel", name}});
        auto ready = button.Value()->Construct(
            {.content = preview.Value(),
             .style = SwatchButtonStyle(PreviewLook(FindUiHostServices())),
             .onClicked = Delegate<void()>::CreateLambda(
                 [this, channel]() noexcept { onEditCurve_.ExecuteIfBound(channel); })});
        if (ready) {
            ready = SetTextToolTip(*button.Value(), allocator_, shaper_, tip);
        }

        if (ready) {
            ready = button.Value()->SetAccessibility(tip, {}, AccessibleBehavior::Custom,
                                                     AccessibleBehavior::Auto, false);
        }

        if (ready) {
            ready = parts.stack->TryAddSlot(button.Value(), Auto);
        }

        if (!ready) {
            return ready;
        }

        button.Value()->SetEnabled(onEditCurve_.IsBound());
        parts.previews[channel] = preview.Value();
        parts.previewButtons[channel] = button.Value();
    }

    return Result<void>::Success();
}

Result<Interval<double>> DistributionValueBox::GradientTime() noexcept {
    // 보이는 시간 밖에 키가 있으면 거기까지 넓힌다.
    Interval<double> time = args_.gradientTime;
    Array<CurveKeyView> keys(allocator_);
    const uint32 channels = StoredChannels();
    for (uint32 channel = 0; channel < channels; ++channel) {
        if (auto read = source_->Curve(channel).ReadKeys(keys); !read) {
            return Result<Interval<double>>::Failure(read.Error());
        }

        if (!keys.IsEmpty()) {
            time.min = math::Min(time.min, keys[0].time);
            time.max = math::Max(time.max, keys[keys.Size() - 1].time);
        }
    }

    return Result<Interval<double>>::Success(time);
}

void DistributionValueBox::FitGradientTime() noexcept {
    if (!parts_ || !parts_->gradient) {
        return;
    }

    auto time = GradientTime();
    auto fitted = time ? Result<void>::Success() : Result<void>::Failure(time.Error());
    if (time && !(time.Value() == parts_->gradient->TimeRange())) {
        fitted = parts_->gradient->SetTimeRange(time.Value());
    }

    if (!fitted) {
        Log::Warning(LogDistributionParts, "The gradient could not show every stop: {Error}",
                     ErrorCodeName(fitted.Error()));
    }
}

Result<void> DistributionValueBox::AddGradient(DistributionParts& parts) noexcept {
    const auto time = GradientTime();
    if (!time) {
        return Result<void>::Failure(time.Error());
    }

    const uint32 channels = StoredChannels();
    auto made = SharedPtr<GradientEditor>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto ready = made ? made.Value()->Initialize({.fontSize = args_.fontSize,
                                                  .time = time.Value(),
                                                  .listener = args_.listener,
                                                  .themes = args_.themes})
                      : Result<void>::Failure(made.Error());
    if (ready) {
        ready = made.Value()->SetSources(
            {&source_->Curve(0), &source_->Curve(1), &source_->Curve(2),
             channels > DistributionColorChannels ? &source_->Curve(3) : nullptr});
    }

    if (ready) {
        parts.gradient = made.Value();
        parts.content = made.Value();
    }

    return ready;
}

void DistributionValueBox::ApplySpacing() noexcept {
    if (!parts_) {
        return;
    }

    auto spaced = SetSlotBefore(*parts_->content, labelGap_);
    if (spaced && parts_->stack && parts_->previews[0]) {
        spaced = parts_->stack->SetSpacing(rowGap_);
    }

    const bool range = parts_->ends[1].Get() != nullptr;
    for (usize at = 0; spaced && range && at < DistributionEndCount; ++at) {
        const Element& label = *parts_->labels[at];
        if (parts_->stack) {
            spaced = parts_->stack->SetSlotBefore(label, at == 0 ? 0.0f : endGap_);
            if (spaced) {
                spaced = parts_->stack->SetSlotBefore(*parts_->ends[at], labelGap_);
            }

            continue;
        }

        const auto row = static_cast<uint32>(at);
        const float top = at == 0 ? 0.0f : rowGap_;
        spaced = parts_->grid->SetSlot(*parts_->labels[at], {.column = 0,
                                                             .row = row,
                                                             .padding = {0, top, labelGap_, 0},
                                                             .vertical = StackAlignment::Center});
        if (spaced) {
            spaced = parts_->grid->SetSlot(*parts_->ends[at],
                                           {.column = 1, .row = row, .padding = {0, top, 0, 0}});
        }
    }

    if (!spaced) {
        Log::Warning(LogDistributionParts, "The value box spacing could not be applied: {Error}",
                     ErrorCodeName(spaced.Error()));
    }
}

void DistributionValueBox::ApplyStyles(const UiHostServices& host) noexcept {
    StackPanel::ApplyStyles(host);
    labelGap_ = host.Metric(DistributionLabelGapMetric);
    endGap_ = host.Metric(DistributionEndGapMetric);
    rowGap_ = host.Metric(DistributionRowGapMetric);
    ApplySpacing();
    if (!parts_) {
        return;
    }

    for (const SharedPtr<Button>& button : parts_->previewButtons) {
        if (!button) {
            continue;
        }

        if (auto styled = button->SetStyle(SwatchButtonStyle(PreviewLook(&host))); !styled) {
            Log::Warning(LogDistributionParts,
                         "The curve preview could not take the theme style: {Error}",
                         ErrorCodeName(styled.Error()));
        }
    }
}

} // namespace rocks::ui
