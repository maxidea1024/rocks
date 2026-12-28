#include "CurveFieldValue.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Curves/CurveKeyFields.h>
#include <ToolElements/Curves/CurveView.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCurveFields{"ToolElements.Curves"};

// 이름을 포함한 칸 하나의 가장 좁은 폭이다.
constexpr float CurveFieldMinWidth = 100;

constexpr TextLiteral CurveFieldTimeText =
    Loc("ToolElements.CurveKeyFields.Time", "Time", {.note = "Label: time of the selected key."});
constexpr TextLiteral CurveFieldValueText = Loc("ToolElements.CurveKeyFields.Value", "Value",
                                                {.note = "Label: value of the selected key."});
constexpr TextLiteral CurveFieldMixedText =
    Loc("ToolElements.CurveKeyFields.MultipleValues", "Multiple Values",
        {.note = "Shown in a number field when the selected keys differ."});

void ShowField(NumericEntryBox& box, const Optional<double>& value, bool mixed,
               bool enabled) noexcept {
    const bool changed = !(box.Value() == value);
    auto shown =
        box.SetUndeterminedText(mixed ? Text(CurveFieldMixedText) : Text::FromValue(StringView()));
    if (shown) {
        shown = box.SetValue(value);
    }

    // 치는 중이어도 값이 밖에서 바뀌었으면 옛 글자를 버린다. 남기면 초점을 잃을 때 옛 값을 쓴다.
    if (shown && changed) {
        shown = box.RevertText();
    }

    if (!shown) {
        Log::Warning(LogCurveFields, "A curve key field could not show its value: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    box.SetEnabled(enabled);
}

} // namespace

CurveKeyFields::CurveKeyFields(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               Platform platform) noexcept
    : StackPanel(allocator, StackDirection::Horizontal), allocator_(allocator),
      shaper_(Move(shaper)), platform_(platform) {
}

CurveKeyFields::~CurveKeyFields() noexcept {
    if (view_) {
        view_->RemoveOnKeysChanged(keysChanged_);
    }
}

NumericEntryBox* CurveKeyFields::TimeBox() const noexcept {
    return time_.Get();
}

NumericEntryBox* CurveKeyFields::ValueBox() const noexcept {
    return value_.Get();
}

Result<SharedPtr<NumericEntryBox>> CurveKeyFields::MakeBox(const Text& label,
                                                           float fontSize) noexcept {
    using Made = Result<SharedPtr<NumericEntryBox>>;
    auto box = SharedPtr<NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto name = MakePlainLabel(allocator_, shaper_, label, fontSize);
    if (!box || !name) {
        return Made::Failure(box ? name.Error() : box.Error());
    }

    auto ready = box.Value()->Initialize(fontSize, false);
    if (ready) {
        ready = box.Value()->SetFractionalDigits(0, CurveFieldDigits);
    }

    if (ready) {
        ready = box.Value()->SetLabel(name.Value(), NumericLabelLocation::Outside);
    }

    return ready ? Move(box) : Made::Failure(ready.Error());
}

Result<void> CurveKeyFields::Initialize(const SharedPtr<CurveView>& view, float fontSize) noexcept {
    return Initialize(view, fontSize, {});
}

Result<void> CurveKeyFields::Initialize(const SharedPtr<CurveView>& view, float fontSize,
                                        const Labels& labels) noexcept {
    if (view_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!view || !shaper_ || !(fontSize > 0) || !math::IsFinite(fontSize)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Text timeText(CurveFieldTimeText);
    const Text valueText(CurveFieldValueText);
    auto time = MakeBox(labels.time ? *labels.time : timeText, fontSize);
    auto value = MakeBox(labels.value ? *labels.value : valueText, fontSize);
    if (!time || !value) {
        return Result<void>::Failure(time ? value.Error() : time.Error());
    }

    auto listening = view->AddOnKeysChanged(
        CurveView::ChangedHandler::CreateLambda([this]() noexcept { Refresh(); }));
    if (!listening) {
        return Result<void>::Failure(listening.Error());
    }

    auto added = TryAddSlot(time.Value(), Fill(1));
    if (added) {
        added = TryAddSlot(value.Value(), Fill(1));
        if (!added) {
            (void)RemoveSlot(*time.Value());
        }
    }

    if (added) {
        added = SetSpacing(FindMetric(CurveKeyFieldsSpacingMetric));
    }

    if (!added) {
        view->RemoveOnKeysChanged(listening.Value());
        return added;
    }

    view_ = view;
    keysChanged_ = listening.Value();
    time_ = time.Value();
    value_ = value.Value();
    time_->SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this](double entered, SpinCommitReason) noexcept { Commit(true, entered); }));
    value_->SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [this](double entered, SpinCommitReason) noexcept { Commit(false, entered); }));
    Refresh();
    return Result<void>::Success();
}

void CurveKeyFields::Refresh() noexcept {
    if (!time_ || !value_) {
        return;
    }

    const CurveSelectionInfo& info = view_->SelectionInfo();
    const bool any = info.keyCount > 0;
    ShowField(*time_, info.time, any, info.timeEditable);
    ShowField(*value_, info.value, any, info.editable);
}

void CurveKeyFields::Commit(bool time, double entered) noexcept {
    const Optional<double> now = time ? view_->SelectionInfo().time : view_->SelectionInfo().value;
    if (!now || !IsSameFieldValue(entered, *now)) {
        if (auto set = time ? view_->SetSelectedTime(entered) : view_->SetSelectedValue(entered);
            !set) {
            Log::Warning(LogCurveFields, "The curve key {Field} could not be set: {Error}",
                         time ? "time" : "value", ErrorCodeName(set.Error()));
        }
    }

    // 넣지 못했으면 칸을 키의 값으로 되돌린다.
    Refresh();
}

Vec2 CurveKeyFields::ComputeDesiredSize(float scale) const noexcept {
    Vec2 size = StackPanel::ComputeDesiredSize(scale);
    if (time_ && value_) {
        // 두 칸은 폭을 똑같이 나눈다. 폭의 합만 바라면 긴 쪽이 잘린다.
        const float wider = math::Max(time_->SlotDesiredSize().x, value_->SlotDesiredSize().x);
        size.x = math::Max(wider, CurveFieldMinWidth) * 2 + GetSpacing();
    }

    return size;
}

void CurveKeyFields::ApplyStyles(const UiHostServices& host) noexcept {
    if (auto spaced = SetSpacing(host.Metric(CurveKeyFieldsSpacingMetric)); !spaced) {
        Log::Warning(LogCurveFields, "The curve key field spacing could not be applied: {Error}",
                     ErrorCodeName(spaced.Error()));
    }
}

} // namespace rocks::ui
