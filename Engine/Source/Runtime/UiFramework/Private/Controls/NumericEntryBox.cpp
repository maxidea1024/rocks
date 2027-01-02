#include "NumericColorBar.h"
#include "NumericEntryLabel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/ToolTipStyle.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogNumericEntryBox{"UiFramework.NumericEntryBox"};

bool IsValidPadding(Vec4 padding) noexcept {
    return padding.IsFinite() && padding.x >= 0 && padding.y >= 0 && padding.z >= 0 &&
           padding.w >= 0;
}

// 스핀 칸의 슬라이더 범위 기본값이다(UE SNumericEntryBox MinSliderValue 0·MaxSliderValue 100).
constexpr double EntrySliderMinimum = 0.0;
constexpr double EntrySliderMaximum = 100.0;
// 툴팁의 범위 구분(기호)과 정확한 값 문구다.
constexpr StringView RangeSeparator = " \xE2\x80\x93 ";
constexpr TextLiteral ExactValueText =
    Loc("UiFramework.NumericEntry.ExactValue", "Exact value: {Value}",
        {.note = "Tooltip of a number box that shows a rounded value; Value is the exact number."});

// 요소에 여백을 둔 칸 하나를 놓는다.
Result<void> Place(Element& child, const Geometry& parent, float x, float y, float width,
                   float height) noexcept {
    return child.ArrangeIfNeeded(parent.MakeChild({math::Max(0.0f, width), math::Max(0.0f, height)},
                                                  {1, 0, 0, 1, x, y}, {}, {}));
}

} // namespace

NumericEntryBox::NumericEntryBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                 Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      undetermined_(NumericUndeterminedText) {
}

NumericEntryBox::~NumericEntryBox() noexcept = default;

Result<void> NumericEntryBox::Initialize(float fontSize, bool allowSpin) noexcept {
    if (text_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    fontSize_ = fontSize;
    // 스핀(있으면) 다음 상자다 — 상자가 위에 그려진다(UE Overlay 슬롯 순서).
    if (allowSpin) {
        auto spin = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!spin) {
            return Result<void>::Failure(spin.Error());
        }

        auto ready = spin.Value()->Initialize(fontSize);
        if (ready) {
            ready = spin.Value()->SetSliderRange(EntrySliderMinimum, EntrySliderMaximum);
        }

        // UE SNumericEntryBox는 "NumericEntrySpinBox" 스타일이다(명시 값이 아니라 테마를 따른다).
        if (ready) {
            ready = spin.Value()->SetSpinBoxStyleName(NumericEntrySpinBoxStyleName);
        }

        if (ready) {
            ready = TryAddChild(spin.Value());
        }

        if (!ready) {
            return ready;
        }

        spin_ = Move(spin.Value());

        spin_->SetOnChanged(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
            // 비운 값을 되살리면 화면은 미정인데 값은 있는 상태가 된다.
            if (!clearedOnCommit_) {
                value_ = value;
            }

            clearedOnCommit_ = false;
            changed_.ExecuteIfBound(value);
        }));
        spin_->SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
            [this](double value, SpinCommitReason reason) noexcept {
                value_ = value;
                committed_.ExecuteIfBound(value, reason);
                clearedOnCommit_ = !value_;
            }));
        spin_->SetOnDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { beginDrag_.ExecuteIfBound(); }));
        spin_->SetOnDragEnd(Delegate<void(double)>::CreateLambda(
            [this](double value) noexcept { endDrag_.ExecuteIfBound(value); }));
    }

    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto ready = box.Value()->Initialize({}, fontSize);
    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (!ready) {
        return ready;
    }

    text_ = Move(box.Value());
    EditableText& editor = text_->Editor();
    editor.SetSelectAllTextWhenFocused(true);
    editor.SetSelectAllTextOnCommit(true);
    editor.SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView text) noexcept { HandleTextChanged(text); }));
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            HandleTextCommitted(text, reason);
        }));
    // 툴팁은 띄울 때 지금 값으로 만든다.
    auto tip = SetToolTipFactory(
        Element::ToolTipFactory::CreateLambda([this]() noexcept { return BuildToolTip(); }));
    if (!tip) {
        return tip;
    }

    SyncFieldVisibility();
    return RefreshText();
}

Result<void> NumericEntryBox::SetValue(Optional<double> value) noexcept {
    if (value && !math::IsFinite(value.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value) {
        const double low = minValue_ ? minValue_.Value() : NumericKindLowest(kind_);
        const double high = maxValue_ ? maxValue_.Value() : NumericKindMax(kind_);
        value = math::Clamp(RoundToNumericKind(value.Value(), kind_), low, high);
    }

    value_ = value;
    clearedOnCommit_ = clearedOnCommit_ && !value_;
    if (spin_ && value_) {
        auto set = spin_->SetValue(value_.Value());
        if (!set) {
            return set;
        }
    }

    SyncFieldVisibility();
    return RefreshText();
}

Optional<double> NumericEntryBox::Value() const noexcept {
    return value_;
}

Result<void> NumericEntryBox::SetUndeterminedText(const Text& text) noexcept {
    if (!text.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Text copy = text.Clone();
    if (!copy.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    undetermined_ = Move(copy);
    return RefreshText();
}

Result<void> NumericEntryBox::SetLabel(const SharedPtr<Element>& label,
                                       NumericLabelLocation location,
                                       Optional<Vec4> padding) noexcept {
    if (padding && !IsValidPadding(*padding)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (label_) {
        (void)RemoveChild(*label_);
        label_.Reset();
    }

    if (label) {
        auto added = TryAddChild(label);
        if (!added) {
            return added;
        }

        label_ = label;
    }

    labelLocation_ = location;
    labelPaddingExplicit_ = padding;
    labelPadding_ = padding ? *padding : FindMetric(NumericEntryLabelPaddingMetric);
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> NumericEntryBox::SetLabelPadding(Optional<Vec4> padding) noexcept {
    if (padding && !IsValidPadding(*padding)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    labelPaddingExplicit_ = padding;
    const Vec4 next = padding ? *padding : FindMetric(NumericEntryLabelPaddingMetric);
    if (next != labelPadding_) {
        labelPadding_ = next;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> NumericEntryBox::SetFieldLeadingInset(float inset) noexcept {
    if (!text_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(inset) || inset < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto set = text_->SetLeadingInset(inset);
    if (set && spin_) {
        set = spin_->SetLeadingInset(inset);
    }

    return set;
}

void NumericEntryBox::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const Vec4 label = labelPaddingExplicit_ ? *labelPaddingExplicit_
                                             : host.Metric(NumericEntryLabelPaddingMetric);
    const Vec4 toggle = host.Metric(NumericEntryTogglePaddingMetric);
    if (label != labelPadding_ || toggle != togglePadding_) {
        labelPadding_ = label;
        togglePadding_ = toggle;
        InvalidateLayout();
    }
}

Result<void> NumericEntryBox::SetToggle(bool display, bool checked) noexcept {
    if (!display) {
        if (toggle_) {
            (void)RemoveChild(*toggle_);
            toggle_.Reset();
        }
    } else if (!toggle_) {
        auto made = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto added = TryAddChild(made.Value());
        if (!added) {
            return added;
        }

        toggle_ = Move(made.Value());
        toggle_->SetOnChanged(
            Delegate<void(CheckState)>::CreateLambda([this](CheckState state) noexcept {
                const bool on = state == CheckState::Checked;
                if (spin_) {
                    spin_->SetEnabled(on);
                }

                if (text_) {
                    text_->SetEnabled(on);
                }

                toggled_.ExecuteIfBound(on);
            }));
    }

    if (toggle_) {
        auto set = toggle_->SetState(checked ? CheckState::Checked : CheckState::Unchecked);
        if (!set) {
            return set;
        }
    }

    // 토글이 없으면 칸은 늘 활성이다.
    const bool enabled = !toggle_ || checked;
    if (spin_) {
        spin_->SetEnabled(enabled);
    }

    if (text_) {
        text_->SetEnabled(enabled);
    }

    InvalidateLayout();
    return Result<void>::Success();
}

bool NumericEntryBox::IsToggleChecked() const noexcept {
    return !toggle_ || toggle_->GetState() == CheckState::Checked;
}

void NumericEntryBox::SetOnToggleChanged(Delegate<void(bool)>&& callback) noexcept {
    toggled_ = Move(callback);
}

Result<void> NumericEntryBox::SetToolTipPrefix(const Text& prefix) noexcept {
    Text copy = prefix.IsEmpty() ? Text() : prefix.Clone();
    if (!prefix.IsEmpty() && !copy.IsValid()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    toolTipPrefix_ = Move(copy);
    return Result<void>::Success();
}

Result<void> NumericEntryBox::SetNumericKind(NumericKind kind) noexcept {
    if (!IsNumericRangeOrdered(kind, minValue_, maxValue_)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetNumericKind(kind);
        if (!set) {
            return set;
        }
    }

    kind_ = kind;
    return SetValue(value_);
}

Result<void> NumericEntryBox::SetValueRange(Optional<double> minimum,
                                            Optional<double> maximum) noexcept {
    if ((minimum && !math::IsFinite(minimum.Value())) ||
        (maximum && !math::IsFinite(maximum.Value())) ||
        (minimum && maximum && minimum.Value() > maximum.Value()) ||
        !IsNumericRangeOrdered(kind_, minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetValueRange(minimum, maximum);
        if (!set) {
            return set;
        }
    }

    minValue_ = minimum;
    maxValue_ = maximum;
    return SetValue(value_);
}

Result<void> NumericEntryBox::SetSliderRange(Optional<double> minimum,
                                             Optional<double> maximum) noexcept {
    return spin_ ? spin_->SetSliderRange(minimum, maximum) : Result<void>::Success();
}

Result<void> NumericEntryBox::SetDelta(double delta) noexcept {
    return spin_ ? spin_->SetDelta(delta) : Result<void>::Success();
}

Result<void> NumericEntryBox::SetFractionalDigits(int32 minimum, int32 maximum) noexcept {
    if (minimum < 0 || maximum < 0 || minimum > MaxNumericFractionalDigits ||
        maximum > MaxNumericFractionalDigits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetFractionalDigits(minimum, maximum);
        if (!set) {
            return set;
        }
    }

    minDigits_ = minimum;
    maxDigits_ = maximum;
    return RefreshText();
}

Result<void> NumericEntryBox::SetUnits(const NumericUnitOptions& units) noexcept {
    if (!IsNumericUnitOptionsValid(units)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetUnits(units);
        if (!set) {
            return set;
        }
    }

    units_ = units;
    return RefreshText();
}

void NumericEntryBox::SetDynamicSliderRange(bool maximum, bool minimum) noexcept {
    if (spin_) {
        spin_->SetDynamicSliderRange(maximum, minimum);
    }
}

void NumericEntryBox::SetOnDynamicSliderRangeChanged(
    Delegate<void(double, bool)>&& callback) noexcept {
    if (spin_) {
        spin_->SetOnDynamicSliderRangeChanged(Move(callback));
    }
}

const Text& NumericEntryBox::ToolTipPrefix() const noexcept {
    return toolTipPrefix_;
}

void NumericEntryBox::ApplyTextContext(const UiHostServices&) noexcept {
    if (value_) {
        return;
    }

    if (auto refreshed = RefreshText(); !refreshed) {
        Log::Error(LogNumericEntryBox,
                   "The undetermined text could not be shown in its window language: {Error}",
                   ErrorCodeName(refreshed.Error()));
    }
}

Result<void> NumericEntryBox::ResolveShownText(const Text& text, String& out) const noexcept {
    out.Clear();
    if (!text.IsValid()) {
        return Result<void>::Success();
    }

    auto resolved = ResolveDisplayText(text, out);
    if (!resolved && resolved.Error() != ErrorCode::OutOfMemory) {
        return Result<void>::Success();
    }

    return resolved;
}

Result<void> NumericEntryBox::SetAllowSpin(bool allow) noexcept {
    if (!text_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (allow && !spin_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (spinAllowed_ != allow) {
        spinAllowed_ = allow;
        SyncFieldVisibility();
        if (auto refreshed = RefreshText(); !refreshed) {
            return refreshed;
        }
    }

    return Result<void>::Success();
}

bool NumericEntryBox::IsSpinAllowed() const noexcept {
    return spin_ && spinAllowed_;
}

SpinBox* NumericEntryBox::Spin() const noexcept {
    return spin_.Get();
}

EditableTextBox* NumericEntryBox::TextBox() const noexcept {
    return text_.Get();
}

CheckBox* NumericEntryBox::Toggle() const noexcept {
    return toggle_.Get();
}

void NumericEntryBox::SetOnValueChanged(Delegate<void(double)>&& callback) noexcept {
    changed_ = Move(callback);
}

void NumericEntryBox::SetOnValueCommitted(
    Delegate<void(double, SpinCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void NumericEntryBox::SetOnUndeterminedCommitted(
    Delegate<bool(StringView, SpinCommitReason)>&& callback) noexcept {
    undeterminedCommitted_ = Move(callback);
}

void NumericEntryBox::SetOnUndeterminedChanged(Delegate<bool(StringView)>&& callback) noexcept {
    undeterminedChanged_ = Move(callback);
}

void NumericEntryBox::SetOnDragBegin(Delegate<void()>&& callback) noexcept {
    beginDrag_ = Move(callback);
}

void NumericEntryBox::SetOnDragEnd(Delegate<void(double)>&& callback) noexcept {
    endDrag_ = Move(callback);
}

NumericFormatOptions NumericEntryBox::FormatOptions() const noexcept {
    return {.kind = kind_, .minFractionalDigits = minDigits_, .maxFractionalDigits = maxDigits_};
}

void NumericEntryBox::SyncFieldVisibility() noexcept {
    // 값이 있고 스핀(허용)이면 스핀, 아니면 상자다(UE Tick 765–790행).
    const bool spinShown = spin_ && spinAllowed_ && value_;
    if (spin_) {
        spin_->SetVisibility(spinShown ? Visibility::Visible : Visibility::Collapsed);
    }

    if (text_) {
        text_->SetVisibility(spinShown ? Visibility::Collapsed : Visibility::Visible);
    }

    InvalidateLayout();
}

Result<void> NumericEntryBox::RefreshText() noexcept {
    // 치는 중에는 글자를 바꾸지 않는다.
    return !text_ || text_->Editor().IsFocused() ? Result<void>::Success() : WriteShownText();
}

Result<void> NumericEntryBox::RevertText() noexcept {
    if (!text_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto shown = WriteShownText();
    return shown && spin_ ? spin_->RevertText() : Move(shown);
}

Result<void> NumericEntryBox::WriteShownText() noexcept {
    String text(allocator_);
    if (value_) {
        auto formatted = FormatNumberWithUnit(value_.Value(), FormatOptions(), units_, text);
        if (!formatted) {
            return formatted;
        }
    } else {
        auto resolved = ResolveShownText(undetermined_, text);
        if (!resolved) {
            return resolved;
        }
    }

    filling_ = true;
    auto set = text_->Editor().SetText(text.View());
    filling_ = false;
    return set;
}

void NumericEntryBox::HandleTextChanged(StringView text) noexcept {
    if (filling_) {
        return;
    }

    // 미정이고 변경용 받는 쪽이 처리하면 바뀐 값을 내지 않는다(UE OnTextChanged —
    // OnUndeterminedValueChanged로 판단한다. 확정용 delegate와는 따로다).
    if (!value_ && undeterminedChanged_.IsBound() && undeterminedChanged_.Execute(text)) {
        return;
    }

    auto parsed = ParseNumberWithUnit(text, value_ ? value_.Value() : 0.0, kind_, units_);
    if (parsed) {
        const double low = minValue_ ? minValue_.Value() : NumericKindLowest(kind_);
        const double high = maxValue_ ? maxValue_.Value() : NumericKindMax(kind_);
        changed_.ExecuteIfBound(math::Clamp(parsed.Value(), low, high));
    }
}

void NumericEntryBox::HandleTextCommitted(StringView text, TextCommitReason reason) noexcept {
    const SpinCommitReason committed =
        reason == TextCommitReason::Enter ? SpinCommitReason::Enter : SpinCommitReason::FocusLost;
    if (!value_ && undeterminedCommitted_.IsBound() &&
        undeterminedCommitted_.Execute(text, committed)) {
        return;
    }

    // 보이는 글은 줄인 수일 수 있다. 손대지 않은 글은 다시 읽지 않고 지금 값을 확정한다(초점만
    // 지나가도 자릿수가 깎이지 않게).
    String current(allocator_);
    const bool untouched = value_ &&
                           FormatNumberWithUnit(value_.Value(), FormatOptions(), units_, current) &&
                           text == current.View();
    auto parsed = untouched
                      ? Result<double>::Success(value_.Value())
                      : ParseNumberWithUnit(text, value_ ? value_.Value() : 0.0, kind_, units_);
    if (parsed) {
        // 값이 생기면 스핀으로 돌아간다(SetValue가 자르고 보인다).
        (void)SetValue(parsed.Value());
        committed_.ExecuteIfBound(value_.Value(), committed);
    }

    // 초점이 남아 있어도 확정한 값으로 글자를 맞춘다.
    filling_ = true;
    String shown(allocator_);
    if (value_ ? FormatNumberWithUnit(value_.Value(), FormatOptions(), units_, shown).IsOk()
               : ResolveShownText(undetermined_, shown).IsOk()) {
        (void)text_->Editor().SetText(shown.View());
    }

    filling_ = false;
}

Result<SharedPtr<Element>> NumericEntryBox::BuildToolTip() noexcept {
    if (!shaper_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    StringBuilder<> line(allocator_);
    String value(allocator_);
    NumericFormatOptions options = FormatOptions();
    options.indicateNearlyInteger = true;
    Result<void> written = Result<void>::Success();
    if (value_) {
        written = FormatNumberWithUnit(value_.Value(), options, units_, value);
    } else {
        written = ResolveShownText(undetermined_, value);
    }

    // 거의 정수 표시("...")면 정확한 값을 보인다(UE NearZeroWarning_ToolTip).
    const bool nearly = value_ && value.View().Contains("...");
    String prefix(allocator_);
    if (written) {
        written = ResolveShownText(toolTipPrefix_, prefix);
    }

    if (written) {
        written = line.TryAppend(prefix.View());
    }

    if (written && nearly) {
        StringBuilder<> exact(allocator_);
        String shown(allocator_);
        written = exact.TryAppendFormat("{:e}", value_.Value());
        if (written) {
            written = ResolveShownText(
                ExactValueText.Format({{"Value", Text::FromValue(exact.View())}}), shown);
        }

        if (written) {
            written = line.TryAppend(shown.View());
        }
    } else if (written) {
        written = line.TryAppend(value.View());
    }

    // 범위가 둘 다 있으면 붙인다(Rocks 보강 — 24.6절).
    if (written && minValue_ && maxValue_) {
        String low(allocator_);
        String high(allocator_);
        written = FormatNumber(minValue_.Value(), FormatOptions(), low);
        if (written) {
            written = FormatNumber(maxValue_.Value(), FormatOptions(), high);
        }

        if (written) {
            written = line.TryAppend(" (");
        }

        if (written) {
            written = line.TryAppend(low.View());
        }

        if (written) {
            written = line.TryAppend(RangeSeparator);
        }

        if (written) {
            written = line.TryAppend(high.View());
        }

        if (written) {
            written = line.TryAppend(")");
        }
    }

    if (!written) {
        return Result<SharedPtr<Element>>::Failure(written.Error());
    }

    // 값 줄이지만 묶는다 — 툴팁 안(트리 안)이라 열린 채 글꼴 언어가 바뀌어도 스스로 다시
    // 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4).
    auto tip = SharedPtr<ToolTip>::TryMake(allocator_, allocator_);
    Text content = Text::FromValue(line.View());
    if (!tip || !content.IsValid()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto label = MakePlainLabel(allocator_, shaper_, content, ToolTipTextSize(*this));
    if (!label) {
        return Result<SharedPtr<Element>>::Failure(label.Error());
    }

    if (auto built = tip.Value()->Construct({.text = label.Value()}); !built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<Element>>::Success(tip.Value());
}

Result<SharedPtr<Element>> NumericEntryBox::MakeLabel(Allocator& allocator,
                                                      const SharedPtr<TextShaper>& shaper,
                                                      const Text& text, float fontSize,
                                                      ColorRef foreground,
                                                      ColorRef background) noexcept {
    if (!shaper || !text.IsValid()) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = SharedPtr<NumericEntryLabel>::TryMake(allocator, allocator, background);
    auto glyphs = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!label || !glyphs) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = BindPlainLabel(*glyphs.Value(), shaper, BlankIfEmpty(text), fontSize);
    if (ready) {
        ready = label.Value()->TryAddChild(glyphs.Value());
    }

    if (ready) {
        ready = label.Value()->SetForegroundColor(foreground);
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<Element>>::Success(label.Value());
}

Result<SharedPtr<Element>> NumericEntryBox::MakeNarrowColorLabel(Allocator& allocator,
                                                                 LinearColor color) noexcept {
    auto bar = SharedPtr<NumericColorBar>::TryMake(allocator, allocator, color);
    if (!bar) {
        return Result<SharedPtr<Element>>::Failure(bar.Error());
    }

    return Result<SharedPtr<Element>>::Success(bar.Value());
}

Vec2 NumericEntryBox::ComputeDesiredSize(float) const noexcept {
    float width = 0;
    float height = 0;
    if (toggle_) {
        const Vec2 size = toggle_->GetDesiredSize();
        width += size.x + togglePadding_.x + togglePadding_.z;
        height = math::Max(height, size.y);
    }

    if (label_ && labelLocation_ == NumericLabelLocation::Outside) {
        const Vec2 size = label_->GetDesiredSize();
        width += size.x + labelPadding_.x + labelPadding_.z;
        height = math::Max(height, size.y + labelPadding_.y + labelPadding_.w);
    }

    Vec2 field{};
    if (spin_ && spin_->GetVisibility() != Visibility::Collapsed) {
        field = spin_->GetDesiredSize();
    }

    if (text_ && text_->GetVisibility() != Visibility::Collapsed) {
        const Vec2 size = text_->GetDesiredSize();
        field = {math::Max(field.x, size.x), math::Max(field.y, size.y)};
    }

    return {width + field.x, math::Max(height, field.y)};
}

Result<void> NumericEntryBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Geometry& self = GetGeometry();
    const Vec2 size = geometry.size;
    float x = 0;
    const bool inside = label_ && labelLocation_ == NumericLabelLocation::Inside;
    if (label_ && !inside) {
        // 바깥 레이블은 칸의 글자와 같은 높이가 되게 세로 가운데에 둔다.
        const Vec2 desired = label_->GetDesiredSize();
        const float room = math::Max(size.y - labelPadding_.y - labelPadding_.w, 0.0f);
        const float height = math::Min(desired.y, room);
        auto placed = Place(*label_, self, x + labelPadding_.x,
                            labelPadding_.y + (room - height) * 0.5f, desired.x, height);
        if (!placed) {
            return placed;
        }

        x += desired.x + labelPadding_.x + labelPadding_.z;
    }

    if (toggle_) {
        const Vec2 desired = toggle_->GetDesiredSize();
        auto placed = Place(*toggle_, self, x + togglePadding_.x, (size.y - desired.y) * 0.5f,
                            desired.x, desired.y);
        if (!placed) {
            return placed;
        }

        x += desired.x + togglePadding_.x + togglePadding_.z;
    }

    const float fieldWidth = size.x - x;
    Element* const fields[] = {spin_.Get(), text_.Get()};
    for (Element* field : fields) {
        if (!field || field->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        auto placed = Place(*field, self, x, 0, fieldWidth, size.y);
        if (!placed) {
            return placed;
        }
    }

    // 안쪽 레이블은 칸 왼쪽 위에 세로 채움으로 겹친다(UE LabelVAlign Fill).
    if (inside) {
        const Vec2 desired = label_->GetDesiredSize();
        auto placed = Place(*label_, self, x + labelPadding_.x, labelPadding_.y, desired.x,
                            size.y - labelPadding_.y - labelPadding_.w);
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
