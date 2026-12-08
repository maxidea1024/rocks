#include <UiWidget/Numeric/NumericEntryBoxWidget.h>
#include "../Binding/BindLiveWidgetEvent.h"
#include "WidgetNumericUnits.h"
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiWidget/Numeric/NumericEntryBoxWidget.generated.h>
#include <UiWidget/Text/WidgetFontSize.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

bool ValidEntryRange(Optional<float> minimum, Optional<float> maximum) noexcept {
    return (!minimum || math::IsFinite(minimum.Value())) &&
           (!maximum || math::IsFinite(maximum.Value())) &&
           (!minimum || !maximum || minimum.Value() <= maximum.Value());
}

Optional<double> EntryBound(bool has, float value) noexcept {
    return has ? Optional<double>(value) : Optional<double>{};
}

} // namespace

NumericEntryBoxWidget::NumericEntryBoxWidget(Allocator& allocator) noexcept
    : undeterminedText_(allocator), label_(allocator), unit_(allocator), displayUnit_(allocator),
      changed_(allocator), committed_(allocator), beginDrag_(allocator), endDrag_(allocator),
      undeterminedCommitted_(allocator) {
    (void)undeterminedText_.TryAssign(NumericUndeterminedText.Source());
}

Result<void> NumericEntryBoxWidget::SetValue(Optional<float> value) noexcept {
    if (value && !math::IsFinite(value.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto& entry = StaticElementCast<NumericEntryBox>(*live);
        auto result = entry.SetValue(value ? Optional<double>(value.Value()) : Optional<double>{});
        if (!result) {
            return result;
        }

        // 칸이 범위·형식으로 맞춘 값을 저장한다.
        const Optional<double> stored = entry.Value();
        value = stored ? Optional<float>(static_cast<float>(stored.Value())) : Optional<float>{};
    }

    const bool has = static_cast<bool>(value);
    const float next = value ? value.Value() : value_;
    if (has == hasValue_ && next == value_) {
        return Result<void>::Success();
    }

    hasValue_ = has;
    value_ = next;
    LogNotifyFailure(NotifyChanged<&NumericEntryBoxWidget::value_>(), "value");
    return Result<void>::Success();
}

Optional<float> NumericEntryBoxWidget::Value() const noexcept {
    return hasValue_ ? Optional<float>(value_) : Optional<float>{};
}

Result<void> NumericEntryBoxWidget::SetValueRange(Optional<float> minimum,
                                                  Optional<float> maximum) noexcept {
    if (!ValidEntryRange(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasMinValue_ = static_cast<bool>(minimum);
    minValue_ = minimum ? minimum.Value() : 0.0f;
    hasMaxValue_ = static_cast<bool>(maximum);
    maxValue_ = maximum ? maximum.Value() : 0.0f;
    if (auto live = CachedElement()) {
        auto result = ApplyRanges(StaticElementCast<NumericEntryBox>(*live));
        if (!result) {
            return result;
        }
    }

    return SetValue(Value());
}

Result<void> NumericEntryBoxWidget::SetSliderRange(Optional<float> minimum,
                                                   Optional<float> maximum) noexcept {
    if (!ValidEntryRange(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasMinSliderValue_ = static_cast<bool>(minimum);
    minSliderValue_ = minimum ? minimum.Value() : 0.0f;
    hasMaxSliderValue_ = static_cast<bool>(maximum);
    maxSliderValue_ = maximum ? maximum.Value() : 0.0f;
    if (auto live = CachedElement()) {
        return ApplyRanges(StaticElementCast<NumericEntryBox>(*live));
    }

    return Result<void>::Success();
}

Result<void> NumericEntryBoxWidget::SetDelta(float delta) noexcept {
    if (!math::IsFinite(delta) || delta < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto result = StaticElementCast<NumericEntryBox>(*live).SetDelta(delta);
        if (!result) {
            return result;
        }
    }

    delta_ = delta;
    return Result<void>::Success();
}

Result<void> NumericEntryBoxWidget::SetFractionalDigits(int32 minimum, int32 maximum) noexcept {
    if (minimum < 0 || maximum < minimum || maximum > MaxNumericFractionalDigits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto result =
            StaticElementCast<NumericEntryBox>(*live).SetFractionalDigits(minimum, maximum);
        if (!result) {
            return result;
        }
    }

    minFractionalDigits_ = minimum;
    maxFractionalDigits_ = maximum;
    return Result<void>::Success();
}

Result<void> NumericEntryBoxWidget::SetUndeterminedText(StringView text) noexcept {
    if (auto live = CachedElement()) {
        // 위젯 속성은 아직 String이다(Docs/Design/Localization 9.2b절 — LZ2c에서 Text).
        auto result =
            StaticElementCast<NumericEntryBox>(*live).SetUndeterminedText(Text::FromValue(text));
        if (!result) {
            return result;
        }
    }

    return undeterminedText_.TryAssign(text);
}

Result<void> NumericEntryBoxWidget::SetLabel(StringView label) noexcept {
    return label_.TryAssign(label);
}

Result<void> NumericEntryBoxWidget::SetUnits(StringView unit, StringView displayUnit,
                                             bool bestFit) noexcept {
    if (!AreWidgetUnitsValid(unit, displayUnit)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto assigned = unit_.TryAssign(unit);
    if (assigned) {
        assigned = displayUnit_.TryAssign(displayUnit);
    }

    if (!assigned) {
        return assigned;
    }

    bestFitUnit_ = bestFit;
    if (auto live = CachedElement()) {
        return StaticElementCast<NumericEntryBox>(*live).SetUnits(
            ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
    }

    return Result<void>::Success();
}

Event<float>& NumericEntryBoxWidget::OnChanged() noexcept {
    return changed_;
}

Event<float, WidgetSpinCommitReason>& NumericEntryBoxWidget::OnCommitted() noexcept {
    return committed_;
}

Event<>& NumericEntryBoxWidget::OnDragBegin() noexcept {
    return beginDrag_;
}

Event<float>& NumericEntryBoxWidget::OnDragEnd() noexcept {
    return endDrag_;
}

Event<const String&, WidgetSpinCommitReason>&
NumericEntryBoxWidget::OnUndeterminedCommitted() noexcept {
    return undeterminedCommitted_;
}

Result<void> NumericEntryBoxWidget::ApplyRanges(NumericEntryBox& entry) const noexcept {
    auto result = entry.SetValueRange(EntryBound(hasMinValue_, minValue_),
                                      EntryBound(hasMaxValue_, maxValue_));
    // 슬라이더 범위를 정하지 않으면 칸 기본(0–100 — 24.6절)을 둔다.
    if (result && (hasMinSliderValue_ || hasMaxSliderValue_)) {
        result = entry.SetSliderRange(EntryBound(hasMinSliderValue_, minSliderValue_),
                                      EntryBound(hasMaxSliderValue_, maxSliderValue_));
    }

    return result;
}

Result<SharedPtr<Element>> NumericEntryBoxWidget::BuildElement(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    auto& allocator = objects.ObjectAllocator();
    const SharedPtr<TextShaper> shaper = tree.Value().Get().Value()->GetTextShaper();
    auto made = SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, shaper,
                                                    tree.Value().Get().Value()->GetPlatform());
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto& entry = *made.Value();
    auto initialized = entry.Initialize(DefaultWidgetFontSize, allowSpin_);
    if (initialized) {
        initialized = ApplyRanges(entry);
    }

    if (initialized) {
        initialized = entry.SetDelta(delta_);
    }

    if (initialized) {
        initialized = entry.SetFractionalDigits(minFractionalDigits_, maxFractionalDigits_);
    }

    if (initialized) {
        initialized = entry.SetUndeterminedText(Text::FromValue(undeterminedText_.View()));
    }

    if (initialized) {
        initialized =
            entry.SetUnits(ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
        initialized = entry.SetValue(Value() ? Optional<double>(value_) : Optional<double>{});
    }

    // 글자 레이블은 셰이퍼가 있어야 만든다(전경 Foreground·바탕 Input — 24.8절).
    if (initialized && !label_.IsEmpty()) {
        auto label = shaper ? NumericEntryBox::MakeLabel(allocator, *shaper, label_.View(),
                                                         DefaultWidgetFontSize,
                                                         ColorRef::FromTheme(ThemeSlot::Foreground),
                                                         ColorRef::FromTheme(ThemeSlot::Input))
                            : Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
        initialized = label ? entry.SetLabel(label.Value(), NumericLabelLocation::Outside)
                            : Result<void>::Failure(label.Error());
    }

    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    entry.SetOnDragBegin(
        BindLiveWidgetEvent(objects, Handle(), &entry, &NumericEntryBoxWidget::beginDrag_));
    entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda(
        [&objects, owner = Handle(), native = &entry](double value) noexcept {
            auto widget =
                objects.ResolveForWrite<NumericEntryBoxWidget>(objects.OwnerAccess(), owner);
            if (widget && widget.Value().Get().Value()->CachedElement().Get() == native) {
                widget.Value().Get().Value()->endDrag_.Broadcast(
                    {objects, objects.OwnerAccess(), owner}, static_cast<float>(value));
            }
        }));
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [&objects, owner = Handle(), native = &entry](double value) noexcept {
            auto widget =
                objects.ResolveForWrite<NumericEntryBoxWidget>(objects.OwnerAccess(), owner);
            if (widget && widget.Value().Get().Value()->CachedElement().Get() == native) {
                widget.Value().Get().Value()->changed_.Broadcast(
                    {objects, objects.OwnerAccess(), owner}, static_cast<float>(value));
            }
        }));
    entry.SetOnValueCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [&objects, owner = Handle(), native = &entry](double value,
                                                      SpinCommitReason reason) noexcept {
            auto widget =
                objects.ResolveForWrite<NumericEntryBoxWidget>(objects.OwnerAccess(), owner);
            if (widget) {
                auto* current = widget.Value().Get().Value();
                if (current->CachedElement().Get() == native) {
                    current->hasValue_ = true;
                    current->value_ = static_cast<float>(value);
                    current->LogNotifyFailure(
                        current->NotifyChanged<&NumericEntryBoxWidget::value_>(), "value");
                    current->committed_.Broadcast({objects, objects.OwnerAccess(), owner},
                                                  static_cast<float>(value),
                                                  ToWidgetSpinCommitReason(reason));
                }
            }
        }));
    // 구독이 있으면 미정 확정 글자를 넘기고(처리함), 없으면 칸이 읽어 값으로 확정한다.
    entry.SetOnUndeterminedCommitted(Delegate<bool(StringView, SpinCommitReason)>::CreateLambda(
        [&objects, owner = Handle(), native = &entry,
         &allocator](StringView text, SpinCommitReason reason) noexcept {
            auto widget =
                objects.ResolveForWrite<NumericEntryBoxWidget>(objects.OwnerAccess(), owner);
            if (!widget) {
                return false;
            }

            auto* current = widget.Value().Get().Value();
            if (current->CachedElement().Get() != native ||
                !current->undeterminedCommitted_.IsBound()) {
                return false;
            }

            String copy(allocator);
            if (!copy.TryAssign(text)) {
                return false;
            }

            current->undeterminedCommitted_.Broadcast({objects, objects.OwnerAccess(), owner}, copy,
                                                      ToWidgetSpinCommitReason(reason));
            return true;
        }));
    return Result<SharedPtr<Element>>::Success(Move(made.Value()));
}

} // namespace rocks::ui
