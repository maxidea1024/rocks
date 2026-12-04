#include <UiWidget/Numeric/VectorInputBoxWidget.h>
#include "WidgetNumericUnits.h"
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiWidget/Numeric/VectorInputBoxWidget.generated.h>
#include <UiWidget/Text/WidgetFontSize.h>
#include <UiWidget/Core/WidgetTree.generated.h>

namespace rocks::ui {

VectorInputBoxWidget::VectorInputBoxWidget(Allocator& allocator) noexcept
    : unit_(allocator), displayUnit_(allocator), changed_(allocator), committed_(allocator),
      beginDrag_(allocator), endDrag_(allocator) {
}

float* VectorInputBoxWidget::ComponentField(uint32 component) noexcept {
    float* const fields[MaxVectorComponents] = {&x_, &y_, &z_, &w_};
    return component < MaxVectorComponents ? fields[component] : nullptr;
}

bool* VectorInputBoxWidget::ComponentFlag(uint32 component) noexcept {
    bool* const flags[MaxVectorComponents] = {&hasX_, &hasY_, &hasZ_, &hasW_};
    return component < MaxVectorComponents ? flags[component] : nullptr;
}

void VectorInputBoxWidget::StoreComponent(uint32 component, float value) noexcept {
    // 사건이 오는 성분은 늘 성분 수 안이다.
    *ComponentField(component) = value;
    *ComponentFlag(component) = true;
    NotifyComponent(component);
}

void VectorInputBoxWidget::NotifyComponent(uint32 component) noexcept {
    switch (component) {
    case 0:
        LogNotifyFailure(NotifyChanged<&VectorInputBoxWidget::x_>(), "x");
        break;
    case 1:
        LogNotifyFailure(NotifyChanged<&VectorInputBoxWidget::y_>(), "y");
        break;
    case 2:
        LogNotifyFailure(NotifyChanged<&VectorInputBoxWidget::z_>(), "z");
        break;
    default:
        LogNotifyFailure(NotifyChanged<&VectorInputBoxWidget::w_>(), "w");
        break;
    }
}

Result<void> VectorInputBoxWidget::SetComponentCount(uint32 count) noexcept {
    if (count < MinVectorComponents || count > MaxVectorComponents) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    componentCount_ = static_cast<int32>(count);
    return Result<void>::Success();
}

uint32 VectorInputBoxWidget::ComponentCount() const noexcept {
    return static_cast<uint32>(componentCount_);
}

Result<void> VectorInputBoxWidget::SetComponent(uint32 component, Optional<float> value) noexcept {
    if (component >= ComponentCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (value && !math::IsFinite(value.Value())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto& vector = StaticElementCast<VectorInputBox>(*live);
        auto result = vector.SetComponent(component, value ? Optional<double>(value.Value())
                                                           : Optional<double>{});
        if (!result) {
            return result;
        }
    }

    *ComponentFlag(component) = static_cast<bool>(value);
    if (value && *ComponentField(component) != value.Value()) {
        *ComponentField(component) = value.Value();
        NotifyComponent(component);
    }

    return Result<void>::Success();
}

Optional<float> VectorInputBoxWidget::Component(uint32 component) const noexcept {
    const float fields[MaxVectorComponents] = {x_, y_, z_, w_};
    const bool flags[MaxVectorComponents] = {hasX_, hasY_, hasZ_, hasW_};
    if (component >= ComponentCount() || !flags[component]) {
        return {};
    }

    return fields[component];
}

void VectorInputBoxWidget::SetAllowSpin(bool enabled) noexcept {
    allowSpin_ = enabled;
}

void VectorInputBoxWidget::SetColorAxisLabels(bool enabled) noexcept {
    colorAxisLabels_ = enabled;
}

Result<void> VectorInputBoxWidget::SetSpinDelta(float delta) noexcept {
    if (!math::IsFinite(delta) || delta < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto result = StaticElementCast<VectorInputBox>(*live).SetSpinDelta(delta);
        if (!result) {
            return result;
        }
    }

    spinDelta_ = delta;
    return Result<void>::Success();
}

Result<void> VectorInputBoxWidget::SetFractionalDigits(int32 minimum, int32 maximum) noexcept {
    if (minimum < 0 || maximum < minimum || maximum > MaxNumericFractionalDigits) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto result =
            StaticElementCast<VectorInputBox>(*live).SetFractionalDigits(minimum, maximum);
        if (!result) {
            return result;
        }
    }

    minFractionalDigits_ = minimum;
    maxFractionalDigits_ = maximum;
    return Result<void>::Success();
}

Result<void> VectorInputBoxWidget::SetUnits(StringView unit, StringView displayUnit,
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
        return StaticElementCast<VectorInputBox>(*live).SetUnits(
            ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
    }

    return Result<void>::Success();
}

Event<int32, float>& VectorInputBoxWidget::OnComponentChanged() noexcept {
    return changed_;
}

Event<int32, float, WidgetSpinCommitReason>& VectorInputBoxWidget::OnComponentCommitted() noexcept {
    return committed_;
}

Event<int32>& VectorInputBoxWidget::OnDragBegin() noexcept {
    return beginDrag_;
}

Event<int32, float>& VectorInputBoxWidget::OnDragEnd() noexcept {
    return endDrag_;
}

Result<SharedPtr<Element>> VectorInputBoxWidget::BuildElement(ObjectRegistry& objects) noexcept {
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
    auto made = SharedPtr<VectorInputBox>::TryMake(allocator, allocator,
                                                   tree.Value().Get().Value()->GetTextShaper(),
                                                   tree.Value().Get().Value()->GetPlatform());
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto& vector = *made.Value();
    auto initialized =
        vector.Initialize(DefaultWidgetFontSize, {.componentCount = ComponentCount(),
                                                  .allowSpin = allowSpin_,
                                                  .colorAxisLabels = colorAxisLabels_});
    if (initialized) {
        initialized = vector.SetSpinDelta(spinDelta_);
    }

    if (initialized) {
        initialized = vector.SetFractionalDigits(minFractionalDigits_, maxFractionalDigits_);
    }

    if (initialized) {
        initialized =
            vector.SetUnits(ResolveWidgetUnits(unit_.View(), displayUnit_.View(), bestFitUnit_));
    }

    for (uint32 i = 0; initialized && i < ComponentCount(); ++i) {
        const Optional<float> value = Component(i);
        initialized =
            vector.SetComponent(i, value ? Optional<double>(value.Value()) : Optional<double>{});
    }

    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    const auto resolve = [&objects](ObjectHandle owner, const Element* native) noexcept {
        auto widget = objects.ResolveForWrite<VectorInputBoxWidget>(objects.OwnerAccess(), owner);
        VectorInputBoxWidget* current =
            widget ? widget.Value().Get().Value() : static_cast<VectorInputBoxWidget*>(nullptr);
        return current && current->CachedElement().Get() == native ? current : nullptr;
    };
    vector.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [&objects, resolve, owner = Handle(), native = &vector](uint32 component,
                                                                double value) noexcept {
            if (VectorInputBoxWidget* current = resolve(owner, native)) {
                current->StoreComponent(component, static_cast<float>(value));
                current->changed_.Broadcast({objects, objects.OwnerAccess(), owner},
                                            static_cast<int32>(component),
                                            static_cast<float>(value));
            }
        }));
    vector.SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [&objects, resolve, owner = Handle(), native = &vector](uint32 component, double value,
                                                                SpinCommitReason reason) noexcept {
            if (VectorInputBoxWidget* current = resolve(owner, native)) {
                current->StoreComponent(component, static_cast<float>(value));
                current->committed_.Broadcast(
                    {objects, objects.OwnerAccess(), owner}, static_cast<int32>(component),
                    static_cast<float>(value), ToWidgetSpinCommitReason(reason));
            }
        }));
    vector.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [&objects, resolve, owner = Handle(), native = &vector](uint32 component) noexcept {
            if (VectorInputBoxWidget* current = resolve(owner, native)) {
                current->beginDrag_.Broadcast({objects, objects.OwnerAccess(), owner},
                                              static_cast<int32>(component));
            }
        }));
    vector.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [&objects, resolve, owner = Handle(), native = &vector](uint32 component,
                                                                double value) noexcept {
            if (VectorInputBoxWidget* current = resolve(owner, native)) {
                current->endDrag_.Broadcast({objects, objects.OwnerAccess(), owner},
                                            static_cast<int32>(component),
                                            static_cast<float>(value));
            }
        }));
    return Result<SharedPtr<Element>>::Success(Move(made.Value()));
}

} // namespace rocks::ui
