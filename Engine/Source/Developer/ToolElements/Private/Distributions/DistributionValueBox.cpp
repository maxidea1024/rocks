#include "../Curves/CurveFieldValue.h"
#include "DistributionModeLook.h"
#include "DistributionParts.h"
#include "DistributionSnapshot.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Distributions/DistributionCustomContent.h>
#include <ToolElements/Distributions/DistributionIcons.h>
#include <ToolElements/Distributions/DistributionValueBox.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

// 분포 값 칸의 상태와 편집이다. 방식마다의 칸은 DistributionParts.cpp가
// 만든다(Docs/Design/UiToolkit 53.12.7절).

namespace rocks::ui {

namespace {

constexpr LogCategory LogDistribution{"ToolElements.Distributions"};
constexpr uint32 DistributionColorChannels = 3;
// 색 고르기 창이 돌려준 색이 이만큼 안이면 바꾸지 않은 것이다(UE KINDA_SMALL_NUMBER).
constexpr double DistributionColorTolerance = 1.0e-4;

constexpr TextLiteral DistributionModeTipText =
    Loc("ToolElements.DistributionValueBox.ModeToolTip", "{Name} - {Description}",
        {.note = "Tooltip of the button that picks how a value is made."});
constexpr TextLiteral DistributionSetModeText =
    Loc("ToolElements.DistributionValueBox.SetMode", "Change Value Mode", {.note = "Undo entry."});
constexpr TextLiteral DistributionSetValueText =
    Loc("ToolElements.DistributionValueBox.SetValue", "Change Value", {.note = "Undo entry."});
constexpr TextLiteral DistributionSetMinimumText =
    Loc("ToolElements.DistributionValueBox.SetMinimum", "Change Minimum", {.note = "Undo entry."});
constexpr TextLiteral DistributionSetMaximumText =
    Loc("ToolElements.DistributionValueBox.SetMaximum", "Change Maximum", {.note = "Undo entry."});

bool IsUsableArgs(const DistributionValueBox::Args& args) noexcept {
    const auto usable = [](const Optional<double>& value) noexcept {
        return !value || math::IsFinite(*value);
    };
    return math::IsFinite(args.fontSize) && args.fontSize >= 0 && math::IsFinite(args.delta) &&
           args.delta >= 0 && usable(args.minimum) && usable(args.maximum) &&
           (!args.minimum || !args.maximum || *args.minimum <= *args.maximum) &&
           math::IsFinite(args.gradientTime.min) && math::IsFinite(args.gradientTime.max) &&
           args.gradientTime.min < args.gradientTime.max;
}

void Warn(StringView what, ErrorCode error) noexcept {
    Log::Warning(LogDistribution, "The value box {What}: {Error}", what, ErrorCodeName(error));
}

} // namespace

DistributionValueBox::DistributionValueBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                           Platform platform) noexcept
    : StackPanel(allocator, StackDirection::Horizontal), allocator_(allocator),
      shaper_(Move(shaper)), platform_(platform) {
}

DistributionValueBox::~DistributionValueBox() noexcept {
    FinishLive(false);
    ReleaseParts();
    if (modeButton_) {
        modeButton_->DisconnectMenu();
    }
}

Result<void> DistributionValueBox::Initialize(const Args& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !IsUsableArgs(args) || !IsNumericUnitOptionsValid(args.units)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto button = SharedPtr<ComboButton>::TryMake(allocator_, allocator_);
    if (!icon || !button) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(icons::DistributionIconSize);
    auto ready = button.Value()->Construct(
        {.content = icon.Value(),
         .makeMenu = MenuAnchor::MenuFactory::CreateRaw(this, &DistributionValueBox::MakeMenu)});
    if (ready) {
        ready =
            button.Value()->SetThemeComboStyle(SimpleComboBoxStyleName, DefaultSimpleComboBoxStyle);
    }

    if (ready) {
        ready = TryAddSlot(button.Value(), {.alignment = StackAlignment::Center});
    }

    if (!ready) {
        return ready;
    }

    button.Value()->SetVisibility(Visibility::Collapsed);
    modeButton_ = button.Value();
    modeIcon_ = icon.Value();
    args_ = args;
    args_.fontSize = args.fontSize > 0 ? args.fontSize : SmallFontSize;
    labelGap_ = FindMetric(DistributionLabelGapMetric);
    endGap_ = FindMetric(DistributionEndGapMetric);
    rowGap_ = FindMetric(DistributionRowGapMetric);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> DistributionValueBox::SetSource(DistributionSource* source) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    FinishLive(false);
    modeButton_->Close();
    source_ = nullptr;
    auto built = Rebuild();
    if (!built || source == nullptr) {
        return built;
    }

    const uint32 channels = source->ChannelCount();
    if (channels == 0 || channels > MaxDistributionChannels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    source_ = source;
    built = Rebuild();
    if (!built) {
        source_ = nullptr;
        (void)Rebuild();
    }

    return built;
}

void DistributionValueBox::SetOnEditCurve(EditCurveHandler&& handler) noexcept {
    onEditCurve_ = Move(handler);
    if (!parts_) {
        return;
    }

    for (const SharedPtr<Button>& button : parts_->previewButtons) {
        if (button) {
            button->SetEnabled(onEditCurve_.IsBound());
        }
    }
}

uint32 DistributionValueBox::StoredChannels() const noexcept {
    return StoredDistributionChannels(source_->Mode(), source_->ChannelCount());
}

Result<void> DistributionValueBox::SelectMode(const DistributionMode& mode) noexcept {
    if (source_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const DistributionMode current = source_->Mode();
    if (mode == current) {
        return Result<void>::Success();
    }

    bool offered = false;
    for (const DistributionMode& candidate : source_->Modes()) {
        offered = offered || candidate == mode;
    }

    if (!offered || source_->IsReadOnly()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 앞 방식의 칸에 남은 편집을 먼저 끝낸다.
    FinishLive(false);
    ReleaseParts();
    const uint32 channels = source_->ChannelCount();
    DistributionSnapshot before(allocator_);
    DistributionSnapshot after(allocator_);
    auto changed = before.Read(*source_);
    if (changed) {
        changed = after.ConvertFrom(before, mode, channels);
    }

    if (changed) {
        // 저장 모양이 같으면(예: 채널마다 ↔ 색) 값은 그대로 둔다.
        const bool sameStorage =
            current.form == mode.form && StoredDistributionChannels(current, channels) ==
                                             StoredDistributionChannels(mode, channels);
        if (args_.listener != nullptr) {
            args_.listener->BeginEdit(DistributionSetModeText);
        }

        changed = sameStorage ? source_->SetMode(mode) : after.Write(*source_);
        if (!changed) {
            const auto restored = sameStorage ? source_->SetMode(current) : before.Write(*source_);
            if (!restored) {
                Warn("could not restore the previous mode", restored.Error());
            }
        }

        if (args_.listener != nullptr) {
            args_.listener->EndEdit(changed.IsOk());
        }
    }

    auto built = Rebuild();
    return changed ? Move(built) : Move(changed);
}

void DistributionValueBox::Refresh() noexcept {
    Sync();
}

bool DistributionValueBox::IsEditing() const noexcept {
    return live_.active;
}

ComboButton* DistributionValueBox::ModeButton() const noexcept {
    return modeButton_.Get();
}

NumericEntryBox* DistributionValueBox::ValueField(uint32 channel,
                                                  DistributionEnd end) const noexcept {
    if (!parts_) {
        return nullptr;
    }

    const usize at = static_cast<usize>(end);
    if (parts_->vectors[at]) {
        return parts_->vectors[at]->Entry(channel);
    }

    return channel == 0 ? parts_->numbers[at].Get() : nullptr;
}

ColorPickerButton* DistributionValueBox::ColorField(DistributionEnd end) const noexcept {
    return parts_ ? parts_->colors[static_cast<usize>(end)].Get() : nullptr;
}

CurvePreview* DistributionValueBox::Preview(uint32 channel) const noexcept {
    return parts_ && channel < MaxDistributionChannels ? parts_->previews[channel].Get() : nullptr;
}

GradientEditor* DistributionValueBox::Gradient() const noexcept {
    return parts_ ? parts_->gradient.Get() : nullptr;
}

void DistributionValueBox::StartPolling() noexcept {
    if (poll_) {
        return;
    }

    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!app || !self) {
        return;
    }

    auto timer = app->StartFrameTimer(
        self, Delegate<void(double)>::CreateLambda([this](double) noexcept { Sync(); }));
    if (!timer) {
        Warn("cannot follow outside changes", timer.Error());
        return;
    }

    poll_ = timer.Value();
}

void DistributionValueBox::Sync() noexcept {
    // 고치는 중에는 끝난 뒤에 다시 읽는다.
    if (source_ == nullptr || live_.active) {
        return;
    }

    if (!(source_->Mode() == shownMode_) || source_->IsReadOnly() != shownReadOnly_) {
        modeButton_->Close();
        if (auto built = Rebuild(); !built) {
            Warn("could not show the new mode", built.Error());
        }

        return;
    }

    if (const uint64 revision = source_->Revision(); revision != revision_) {
        revision_ = revision;
        ShowValues();
        FitGradientTime();
    }
}

void DistributionValueBox::ReleaseParts() noexcept {
    if (!parts_) {
        return;
    }

    // 사라지는 칸이 초점이나 capture를 잃으며 값을 확정하지 않게 먼저 뗀다.
    for (usize end = 0; end < DistributionEndCount; ++end) {
        if (const SharedPtr<NumericEntryBox>& number = parts_->numbers[end]) {
            number->SetOnValueChanged({});
            number->SetOnValueCommitted({});
            number->SetOnDragBegin({});
            number->SetOnDragEnd({});
        }

        if (const SharedPtr<VectorInputBox>& vector = parts_->vectors[end]) {
            vector->SetOnComponentChanged({});
            vector->SetOnComponentCommitted({});
            vector->SetOnDragBegin({});
            vector->SetOnDragEnd({});
        }

        if (const SharedPtr<ColorPickerButton>& color = parts_->colors[end]) {
            // 취소 알림이 없으면 반영 알림으로 가므로 둘 다 뗀다.
            color->SetOnColorCommitted({});
            color->SetOnCancelled({});
            color->SetOnClosed({});
            color->Close();
        }
    }

    for (const SharedPtr<CurvePreview>& preview : parts_->previews) {
        if (preview) {
            preview->SetSource(nullptr);
        }
    }

    if (parts_->gradient) {
        if (auto cleared = parts_->gradient->SetSources({}); !cleared) {
            Warn("could not release the gradient", cleared.Error());
        }
    }

    (void)RemoveSlot(*parts_->content);
    parts_.Reset();
}

Result<void> DistributionValueBox::Rebuild() noexcept {
    ReleaseParts();
    modeButton_->SetVisibility(source_ != nullptr ? Visibility::Visible : Visibility::Collapsed);
    if (source_ == nullptr) {
        return Result<void>::Success();
    }

    revision_ = source_->Revision();
    shownMode_ = source_->Mode();
    shownReadOnly_ = source_->IsReadOnly();
    auto ready = ShowModeButton();
    if (!ready) {
        return ready;
    }

    auto parts = MakeParts(shownMode_);
    if (!parts) {
        return Result<void>::Failure(parts.Error());
    }

    ready = TryAddSlot(parts.Value()->content, Fill(1));
    if (!ready) {
        return ready;
    }

    parts_ = Move(parts.Value());
    ApplySpacing();
    ShowValues();
    return Result<void>::Success();
}

Result<void> DistributionValueBox::ShowModeButton() noexcept {
    const bool single = source_->ChannelCount() == 1;
    Text name;
    Text description;
    VectorImageKey icon = icons::DistributionCustom;
    if (shownMode_.form != DistributionForm::Custom) {
        name = DistributionModeName(shownMode_, single);
        description = DistributionModeDescription(shownMode_, single);
        icon = DistributionModeIcon(shownMode_);
    } else if (args_.custom != nullptr) {
        name = args_.custom->Name(shownMode_.custom);
        description = args_.custom->Description(shownMode_.custom);
        if (const VectorImageKey own = args_.custom->Icon(shownMode_.custom);
            own != VectorImageKey{}) {
            icon = own;
        }
    }

    auto shown = modeIcon_->SetStyleBrush(
        StyleBrush::Svg(icon, icons::DistributionIconSize, ThemeSlot::Foreground));
    if (shown && !name.IsEmpty()) {
        const Text tip =
            description.IsEmpty()
                ? name.Clone()
                : DistributionModeTipText.Format({{"Name", name}, {"Description", description}});
        shown = SetTextToolTip(*modeButton_, allocator_, shaper_, tip);
        if (shown) {
            shown = modeButton_->SetAccessibility(name, description, AccessibleBehavior::Custom,
                                                  AccessibleBehavior::Custom, false);
        }
    }

    modeButton_->SetEnabled(!shownReadOnly_);
    return shown;
}

void DistributionValueBox::ShowValues() noexcept {
    if (!parts_) {
        return;
    }

    Result<void> shown = Result<void>::Success();
    const uint32 stored = StoredChannels();
    for (usize at = 0; at < DistributionEndCount; ++at) {
        const auto end = static_cast<DistributionEnd>(at);
        double values[MaxDistributionChannels] = {0, 0, 0, 1};
        for (uint32 channel = 0; channel < stored; ++channel) {
            values[channel] = source_->Value(channel, end);
        }

        if (shown && parts_->numbers[at]) {
            shown = parts_->numbers[at]->SetValue(values[0]);
        }

        if (shown && parts_->vectors[at]) {
            shown = parts_->vectors[at]->SetVector({values, stored});
        }

        if (shown && parts_->colors[at]) {
            shown = parts_->colors[at]->SetColor(
                {static_cast<float>(values[0]), static_cast<float>(values[1]),
                 static_cast<float>(values[2]), static_cast<float>(values[3])});
        }
    }

    if (!shown) {
        Warn("could not show a value", shown.Error());
    }

    for (const SharedPtr<CurvePreview>& preview : parts_->previews) {
        if (preview) {
            preview->Refresh();
        }
    }
}

void DistributionValueBox::BeginLive(DistributionEnd end) noexcept {
    if (source_ == nullptr || source_->IsReadOnly()) {
        return;
    }

    FinishLive(true);
    live_ = {.active = true, .end = end};
    const uint32 stored = StoredChannels();
    for (uint32 channel = 0; channel < stored; ++channel) {
        live_.start[channel] = source_->Value(channel, end);
    }
}

void DistributionValueBox::WriteLive(Span<const double> values) noexcept {
    if (!live_.active) {
        return;
    }

    if (!live_.open) {
        bool same = true;
        for (usize channel = 0; channel < values.Size(); ++channel) {
            same = same && values[channel] == live_.start[channel];
        }

        if (same) {
            return;
        }

        live_.open = true;
        if (args_.listener != nullptr) {
            const bool range = shownMode_.form == DistributionForm::Range;
            args_.listener->BeginEdit(!range ? Text(DistributionSetValueText)
                                      : live_.end == DistributionEnd::Minimum
                                          ? Text(DistributionSetMinimumText)
                                          : Text(DistributionSetMaximumText));
        }
    }

    if (auto set = source_->SetValues(live_.end, values, EditChange::Interactive); !set) {
        Warn("could not change the value", set.Error());
    }
}

void DistributionValueBox::WriteLive(uint32 channel, double value) noexcept {
    if (!live_.active) {
        return;
    }

    double values[MaxDistributionChannels] = {};
    const uint32 stored = StoredChannels();
    for (uint32 index = 0; index < stored; ++index) {
        values[index] = index == channel ? value : source_->Value(index, live_.end);
    }

    WriteLive({values, stored});
}

void DistributionValueBox::FinishLive(bool keep) noexcept {
    if (!live_.active) {
        return;
    }

    live_.active = false;
    if (live_.open) {
        live_.open = false;
        const uint32 stored = StoredChannels();
        double values[MaxDistributionChannels] = {};
        bool same = true;
        for (uint32 channel = 0; channel < stored; ++channel) {
            values[channel] = source_->Value(channel, live_.end);
            same = same && values[channel] == live_.start[channel];
        }

        bool applied = false;
        if (keep && !same) {
            auto set = source_->SetValues(live_.end, {values, stored}, EditChange::Final);
            applied = set.IsOk();
            if (!applied) {
                Warn("could not keep the value", set.Error());
            }
        }

        if (!applied) {
            if (auto set = source_->SetValues(live_.end, {live_.start, stored}, EditChange::Final);
                !set) {
                Warn("could not restore the value", set.Error());
            }
        }

        if (args_.listener != nullptr) {
            args_.listener->EndEdit(applied);
        }
    }

    revision_ = source_->Revision();
    ShowValues();
}

void DistributionValueBox::CommitNumber(uint32 channel, DistributionEnd end,
                                        double value) noexcept {
    if (source_ == nullptr || live_.active) {
        return;
    }

    if (!IsSameFieldValue(value, source_->Value(channel, end))) {
        BeginLive(end);
        WriteLive(channel, value);
        FinishLive(true);
        return;
    }

    // 고치지 않았으면 칸을 원래 값으로 되돌린다.
    ShowValues();
}

void DistributionValueBox::WriteColor(DistributionEnd end, const LinearColor& color) noexcept {
    if (source_ == nullptr) {
        return;
    }

    if (!live_.active || live_.end != end) {
        BeginLive(end);
    }

    const double values[] = {static_cast<double>(color.r), static_cast<double>(color.g),
                             static_cast<double>(color.b), static_cast<double>(color.a)};
    const uint32 stored =
        math::Clamp(StoredChannels(), DistributionColorChannels, MaxDistributionChannels);
    // 확인은 색을 바꾸지 않아도 알린다. HSV를 거친 반올림은 바꾼 것이 아니다.
    bool same = !live_.open;
    for (uint32 channel = 0; channel < stored; ++channel) {
        same = same && math::Abs(values[channel] - source_->Value(channel, end)) <=
                           DistributionColorTolerance;
    }

    if (!same) {
        WriteLive({values, stored});
    }
}

Result<SharedPtr<Element>> DistributionValueBox::MakeMenu() noexcept {
    using Made = Result<SharedPtr<Element>>;
    if (source_ == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *modeButton_, shaper_, *modeButton_);
    if (!context) {
        return Made::Failure(context.Error());
    }

    const bool single = source_->ChannelCount() == 1;
    MenuBuilder menu(context.Value(), modeButton_.Get());
    for (const DistributionMode& mode : source_->Modes()) {
        const bool custom = mode.form == DistributionForm::Custom;
        if (custom && args_.custom == nullptr) {
            continue;
        }

        VectorImageKey icon = custom ? args_.custom->Icon(mode.custom) : DistributionModeIcon(mode);
        if (icon == VectorImageKey{}) {
            icon = icons::DistributionCustom;
        }

        menu.AddEntry(custom ? args_.custom->Name(mode.custom) : DistributionModeName(mode, single),
                      {.execute = Delegate<void()>::CreateLambda([this, mode]() noexcept {
                           if (auto selected = SelectMode(mode); !selected) {
                               Warn("could not change the mode", selected.Error());
                           }
                       }),
                       .isChecked = Delegate<bool()>::CreateLambda([this, mode]() noexcept {
                           return source_ != nullptr && source_->Mode() == mode;
                       }),
                       .check = MenuCheckKind::Radio,
                       .icon = icon,
                       .toolTip = custom ? args_.custom->Description(mode.custom)
                                         : DistributionModeDescription(mode, single)});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(panel.Value()) : Made::Failure(panel.Error());
}

Result<void> DistributionValueBox::Arrange(const Geometry& geometry) noexcept {
    StartPolling();
    return StackPanel::Arrange(geometry);
}

} // namespace rocks::ui
