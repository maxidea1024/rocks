#include <UiFramework/Controls/RotatorInputBox.h>

namespace rocks::ui {

namespace {

// 성분 이름이다(UE AxisDisplayInfo::GetRotationAxisNameShort — 툴팁 접두 "Roll: 값").
constexpr TextLiteral RotatorComponentNames[RotatorComponentCount] = {
    Loc("UiFramework.RotatorInputBox.Roll", "Roll"),
    Loc("UiFramework.RotatorInputBox.Pitch", "Pitch"),
    Loc("UiFramework.RotatorInputBox.Yaw", "Yaw")};

// 각도 단위다(저장·표시 모두 도).
NumericUnitOptions DegreeUnits(bool display) noexcept {
    NumericUnitOptions units;
    if (display) {
        units.underlying = NumericUnit::Degrees;
    }

    return units;
}

} // namespace

RotatorInputBox::RotatorInputBox(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                 Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

Result<void> RotatorInputBox::Initialize(float fontSize,
                                         const RotatorInputOptions& options) noexcept {
    if (vector_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 표시 순서는 0–2의 순열이어야 한다(UE는 ensure — 넷째 값은 쓰지 않는다).
    bool seen[RotatorComponentCount] = {};
    for (uint32 slot = 0; slot < RotatorComponentCount; ++slot) {
        const uint32 index = options.swizzle[slot];
        if (index >= RotatorComponentCount || seen[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        seen[index] = true;
    }

    auto vector = SharedPtr<VectorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!vector) {
        return Result<void>::Failure(vector.Error());
    }

    VectorInputOptions vectorOptions;
    vectorOptions.componentCount = RotatorComponentCount;
    vectorOptions.allowSpin = options.allowSpin;
    vectorOptions.colorAxisLabels = options.colorAxisLabels;
    vectorOptions.displayToggle = options.displayToggle;
    for (uint32 slot = 0; slot < RotatorComponentCount; ++slot) {
        vectorOptions.swizzle[slot] = options.swizzle[slot];
    }

    VectorInputBox& box = *vector.Value();
    auto made = box.Initialize(fontSize, vectorOptions);
    for (uint32 i = 0; made && i < RotatorComponentCount; ++i) {
        made = box.SetComponentName(i, RotatorComponentNames[i]);
    }

    if (made) {
        made = box.SetSpinDelta(RotatorSpinDelta);
    }

    if (made) {
        box.SetLinearDeltaSensitivity(RotatorLinearDeltaSensitivity);
        made = box.SetUnits(DegreeUnits(options.displayUnits));
    }

    if (made) {
        made = TryAddChild(vector.Value());
    }

    if (!made) {
        return made;
    }

    box.SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept { HandleChanged(component, value); }));
    box.SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [this](uint32 component, double value, SpinCommitReason reason) noexcept {
            HandleCommitted(component, value, reason);
        }));
    box.SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [this](uint32 component) noexcept { beginSlider_.ExecuteIfBound(component); }));
    box.SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            endSlider_.ExecuteIfBound(component, value);
        }));
    vector_ = vector.Value();
    return Result<void>::Success();
}

VectorInputBox* RotatorInputBox::Vector() const noexcept {
    return vector_.Get();
}

Result<void> RotatorInputBox::SetRotator(const Rotator<double>& rotator) noexcept {
    if (!vector_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = vector_->SetComponent(RotatorRollComponent, rotator.roll);
    if (set) {
        set = vector_->SetComponent(RotatorPitchComponent, rotator.pitch);
    }

    if (set) {
        set = vector_->SetComponent(RotatorYawComponent, rotator.yaw);
    }

    return set;
}

Optional<Rotator<double>> RotatorInputBox::GetRotator() const noexcept {
    const Optional<double> roll = GetComponent(RotatorRollComponent);
    const Optional<double> pitch = GetComponent(RotatorPitchComponent);
    const Optional<double> yaw = GetComponent(RotatorYawComponent);
    if (!roll || !pitch || !yaw) {
        return {};
    }

    return Rotator<double>(*pitch, *yaw, *roll);
}

Result<void> RotatorInputBox::SetComponent(uint32 component, Optional<double> value) noexcept {
    if (!vector_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (component >= RotatorComponentCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return vector_->SetComponent(component, value);
}

Optional<double> RotatorInputBox::GetComponent(uint32 component) const noexcept {
    if (!vector_ || component >= RotatorComponentCount) {
        return {};
    }

    return vector_->Component(component);
}

Result<void> RotatorInputBox::SetSliderRange(Optional<double> minimum,
                                             Optional<double> maximum) noexcept {
    if (!vector_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> set = Result<void>::Success();
    for (uint32 i = 0; set && i < RotatorComponentCount; ++i) {
        set = vector_->SetSliderRange(i, minimum, maximum);
        if (set) {
            set = vector_->SetValueRange(i, minimum, maximum);
        }
    }

    return set;
}

Result<void> RotatorInputBox::SetValueRange(Optional<double> minimum,
                                            Optional<double> maximum) noexcept {
    if (!vector_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> set = Result<void>::Success();
    for (uint32 i = 0; set && i < RotatorComponentCount; ++i) {
        set = vector_->SetValueRange(i, minimum, maximum);
    }

    return set;
}

Result<void> RotatorInputBox::SetDisplayUnits(bool display) noexcept {
    if (!vector_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return vector_->SetUnits(DegreeUnits(display));
}

void RotatorInputBox::SetOnRotatorChanged(
    Delegate<void(const Rotator<double>&)>&& callback) noexcept {
    rotatorChanged_ = Move(callback);
}

void RotatorInputBox::SetOnRotatorCommitted(
    Delegate<void(const Rotator<double>&, SpinCommitReason)>&& callback) noexcept {
    rotatorCommitted_ = Move(callback);
}

void RotatorInputBox::SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept {
    componentChanged_ = Move(callback);
}

void RotatorInputBox::SetOnComponentCommitted(
    Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept {
    componentCommitted_ = Move(callback);
}

void RotatorInputBox::SetOnBeginSliderMovement(Delegate<void(uint32)>&& callback) noexcept {
    beginSlider_ = Move(callback);
}

void RotatorInputBox::SetOnEndSliderMovement(Delegate<void(uint32, double)>&& callback) noexcept {
    endSlider_ = Move(callback);
}

void RotatorInputBox::HandleChanged(uint32 component, double value) noexcept {
    componentChanged_.ExecuteIfBound(component, value);
    if (const Optional<Rotator<double>> rotator = GetRotator()) {
        rotatorChanged_.ExecuteIfBound(*rotator);
    }
}

void RotatorInputBox::HandleCommitted(uint32 component, double value,
                                      SpinCommitReason reason) noexcept {
    componentCommitted_.ExecuteIfBound(component, value, reason);
    if (const Optional<Rotator<double>> rotator = GetRotator()) {
        rotatorCommitted_.ExecuteIfBound(*rotator, reason);
    }
}

Vec2 RotatorInputBox::ComputeDesiredSize(float) const noexcept {
    return vector_ ? vector_->GetDesiredSize() : Vec2{};
}

Result<void> RotatorInputBox::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!vector_) {
        return Result<void>::Success();
    }

    return vector_->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui
