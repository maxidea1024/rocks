#include <UiWidget/Numeric/SpinBoxWidget.h>
#include "../Binding/BindLiveWidgetEvent.h"
#include "WidgetNumericUnits.h"
#include <UiFramework/Controls/SpinBox.h>
#include <UiWidget/Numeric/SpinBoxWidget.generated.h>
#include <UiWidget/Text/WidgetFontSize.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

namespace {

// 범위 쌍이 올바른지다(비유한·최소 > 최대면 거짓).
bool ValidSpinRange(Optional<float> minimum, Optional<float> maximum) noexcept {
    return (!minimum || math::IsFinite(minimum.Value())) &&
           (!maximum || math::IsFinite(maximum.Value())) &&
           (!minimum || !maximum || minimum.Value() <= maximum.Value());
}

Optional<double> SpinBound(bool has, float value) noexcept {
    return has ? Optional<double>(value) : Optional<double>{};
}

} // namespace

SpinBoxWidget::SpinBoxWidget(Allocator& allocator) noexcept
    : unit_(allocator), displayUnit_(allocator), committed_(allocator), beginDrag_(allocator),
      endDrag_(allocator), changed_(allocator) {
}

Result<void> SpinBoxWidget::SetValue(float value) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    float next = value;
    if (hasMinValue_ && next < minValue_) {
        next = minValue_;
    }

    if (hasMaxValue_ && next > maxValue_) {
        next = maxValue_;
    }

    if (auto live = CachedElement()) {
        auto result = StaticElementCast<SpinBox>(*live).SetValue(next);
        if (!result) {
            return result;
        }
    }

    if (next == value_) {
        return Result<void>::Success();
    }

    value_ = next;
    LogNotifyFailure(NotifyChanged<&SpinBoxWidget::value_>(), "value");
    return Result<void>::Success();
}

float SpinBoxWidget::Value() const noexcept {
    return value_;
}

Result<void> SpinBoxWidget::SetValueRange(Optional<float> minimum,
                                          Optional<float> maximum) noexcept {
    if (!ValidSpinRange(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasMinValue_ = static_cast<bool>(minimum);
    minValue_ = minimum ? minimum.Value() : 0.0f;
    hasMaxValue_ = static_cast<bool>(maximum);
    maxValue_ = maximum ? maximum.Value() : 0.0f;
    if (auto live = CachedElement()) {
        auto result = ApplyRanges(StaticElementCast<SpinBox>(*live));
        if (!result) {
            return result;
        }
    }

    // 값도 새 범위로 자른다.
    return SetValue(value_);
}

Result<void> SpinBoxWidget::SetSliderRange(Optional<float> minimum,
                                           Optional<float> maximum) noexcept {
    if (!ValidSpinRange(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    hasMinSliderValue_ = static_cast<bool>(minimum);
    minSliderValue_ = minimum ? minimum.Value() : 0.0f;
    hasMaxSliderValue_ = static_cast<bool>(maximum);
    maxSliderValue_ = maximum ? maximum.Value() : 0.0f;
    if (auto live = CachedElement()) {
        return ApplyRanges(StaticElementCast<SpinBox>(*live));
    }

    return Result<void>::Success();
}

Result<void> SpinBoxWidget::SetDelta(float delta) noexcept {
    if (!math::IsFinite(delta) || delta < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto result = StaticElementCast<SpinBox>(*live).SetDelta(delta);
        if (!result) {
            return result;
        }
    }

    delta_ = delta;
    return Result<void>::Success();
}

void SpinBoxWidget::SetAlwaysUsesDeltaSnap(bool enabled) noexcept {
    alwaysUsesDeltaSnap_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<SpinBox>(*live).SetAlwaysUsesDeltaSnap(enabled);
    }
}

Result<void> SpinBoxWidget::SetFractionalDigits(int32 minimum, int32 maximum) noexcept {
    if (minimum < 0 || maximum < minimum || maximum > MaxNumericFractionalDigits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto updated = StaticElementCast<SpinBox>(*live).SetFractionalDigits(minimum, maximum);
        if (!updated) {
            return updated;
        }
    }

    minFractionalDigits_ = minimum;
    maxFractionalDigits_ = maximum;
    return Result<void>::Success();
}

void SpinBoxWidget::SetSliderEnabled(bool enabled) noexcept {
    sliderEnabled_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<SpinBox>(*live).SetSliderEnabled(enabled);
    }
}

Result<void> SpinBoxWidget::SetSliderExponent(float exponent) noexcept {
    if (!math::IsFinite(exponent) || exponent <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto updated = StaticElementCast<SpinBox>(*live).SetSliderExponent(exponent);
        if (!updated) {
            return updated;
        }
    }

    sliderExponent_ = exponent;
    return Result<void>::Success();
}

Result<void> SpinBoxWidget::SetMinDesiredWidth(float width) noexcept {
    if (!math::IsFinite(width) || width < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto updated = StaticElementCast<SpinBox>(*live).SetMinDesiredWidth(width);
        if (!updated) {
            return updated;
        }
    }

    minDesiredWidth_ = width;
    return Result<void>::Success();
}

void SpinBoxWidget::SetWheelEnabled(bool enabled) noexcept {
    wheelEnabled_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<SpinBox>(*live).SetWheelEnabled(enabled);
    }
}

void SpinBoxWidget::SetClearKeyboardFocusOnCommit(bool enabled) noexcept {
    clearKeyboardFocusOnCommit_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<SpinBox>(*live).SetClearKeyboardFocusOnCommit(enabled);
    }
}

void SpinBoxWidget::SetSelectAllTextOnCommit(bool enabled) noexcept {
    selectAllTextOnCommit_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<SpinBox>(*live).SetSelectAllTextOnCommit(enabled);
    }
}

Result<void> SpinBoxWidget::SetUnits(StringView unit, StringView displayUnit,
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
        return StaticElementCast<SpinBox>(*live).SetUnits(
            ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
    }

    return Result<void>::Success();
}

Event<float>& SpinBoxWidget::OnChanged() noexcept {
    return changed_;
}

Event<float, WidgetSpinCommitReason>& SpinBoxWidget::OnCommitted() noexcept {
    return committed_;
}

Event<>& SpinBoxWidget::OnDragBegin() noexcept {
    return beginDrag_;
}

Event<float>& SpinBoxWidget::OnDragEnd() noexcept {
    return endDrag_;
}

Result<void> SpinBoxWidget::ApplyRanges(SpinBox& box) const noexcept {
    auto result =
        box.SetValueRange(SpinBound(hasMinValue_, minValue_), SpinBound(hasMaxValue_, maxValue_));
    if (result) {
        result = box.SetSliderRange(SpinBound(hasMinSliderValue_, minSliderValue_),
                                    SpinBound(hasMaxSliderValue_, maxSliderValue_));
    }

    return result;
}

Result<SharedPtr<Element>> SpinBoxWidget::BuildElement(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, Handle());
    if (!outer) {
        return Result<SharedPtr<Element>>::Failure(outer.Error());
    }

    auto tree = objects.Resolve<WidgetTree>(access, outer.Value());
    if (!tree) {
        return Result<SharedPtr<Element>>::Failure(tree.Error());
    }

    // 숫자 글자는 편집기 자식이 셰이핑한다(24.5절 — 트리의 셰이퍼).
    auto& allocator = objects.ObjectAllocator();
    auto made = SharedPtr<SpinBox>::TryMake(allocator, allocator,
                                            tree.Value().Get().Value()->FindTextShaper(objects),
                                            tree.Value().Get().Value()->FindPlatform(objects));
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    // 모양은 "SpinBox" 스타일이다(Initialize 기본 — UMG WidgetStyle 런타임 기본).
    auto& box = *made.Value();
    auto initialized = box.Initialize(DefaultWidgetFontSize);
    if (initialized) {
        initialized = ApplyRanges(box);
    }

    if (initialized) {
        initialized = box.SetDelta(delta_);
    }

    if (initialized) {
        initialized = box.SetFractionalDigits(minFractionalDigits_, maxFractionalDigits_);
    }

    if (initialized) {
        initialized = box.SetSliderExponent(sliderExponent_);
    }

    if (initialized) {
        initialized = box.SetMinDesiredWidth(minDesiredWidth_);
    }

    if (initialized) {
        initialized =
            box.SetUnits(ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
        initialized = box.SetValue(value_);
    }

    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    box.SetAlwaysUsesDeltaSnap(alwaysUsesDeltaSnap_);
    box.SetSliderEnabled(sliderEnabled_);
    box.SetWheelEnabled(wheelEnabled_);
    box.SetClearKeyboardFocusOnCommit(clearKeyboardFocusOnCommit_);
    box.SetSelectAllTextOnCommit(selectAllTextOnCommit_);
    box.SetOnDragBegin(BindLiveWidgetEvent(objects, Handle(), &box, &SpinBoxWidget::beginDrag_));
    box.SetOnDragEnd(Delegate<void(double)>::CreateLambda(
        [&objects, owner = Handle(), native = &box](double value) noexcept {
            auto widget = objects.ResolveForWrite<SpinBoxWidget>(objects.OwnerAccess(), owner);
            if (widget && widget.Value().Get().Value()->CachedElement().Get() == native) {
                widget.Value().Get().Value()->endDrag_.Broadcast(
                    {objects, objects.OwnerAccess(), owner}, static_cast<float>(value));
            }
        }));
    box.SetOnCommitted(Delegate<void(double, SpinCommitReason)>::CreateLambda(
        [&objects, owner = Handle(), native = &box](double value,
                                                    SpinCommitReason reason) noexcept {
            auto widget = objects.ResolveForWrite<SpinBoxWidget>(objects.OwnerAccess(), owner);
            if (widget) {
                auto* current = widget.Value().Get().Value();
                if (current->CachedElement().Get() == native) {
                    current->value_ = static_cast<float>(value);
                    current->LogNotifyFailure(current->NotifyChanged<&SpinBoxWidget::value_>(),
                                              "value");
                    current->committed_.Broadcast({objects, objects.OwnerAccess(), owner},
                                                  static_cast<float>(value),
                                                  ToWidgetSpinCommitReason(reason));
                }
            }
        }));
    box.SetOnChanged(Delegate<void(double)>::CreateLambda(
        [&objects, owner = Handle(), native = &box](double value) noexcept {
            auto widget = objects.ResolveForWrite<SpinBoxWidget>(objects.OwnerAccess(), owner);
            if (widget) {
                auto* current = widget.Value().Get().Value();
                if (current->CachedElement().Get() == native) {
                    current->value_ = static_cast<float>(value);
                    current->LogNotifyFailure(current->NotifyChanged<&SpinBoxWidget::value_>(),
                                              "value");
                    current->changed_.Broadcast({objects, objects.OwnerAccess(), owner},
                                                static_cast<float>(value));
                }
            }
        }));
    return Result<SharedPtr<Element>>::Success(Move(made.Value()));
}

} // namespace rocks::ui
