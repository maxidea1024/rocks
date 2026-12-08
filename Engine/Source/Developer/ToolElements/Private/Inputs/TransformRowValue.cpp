#include <ToolElements/Inputs/TransformRowValue.h>
#include <Core/Diagnostics/Log.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTransformRow{"ToolElements.TransformRowValue"};
// 잠금 아이콘 크기다(UE Icons.Lock·Icons.Unlock 16).
constexpr Vec2 TransformLockIconSize{16.0f, 16.0f};

StyleBrush LockBrush(bool locked) noexcept {
    return StyleBrush::SvgForeground(locked ? icons::Lock : icons::Unlock, TransformLockIconSize);
}

} // namespace

TransformRowValue::TransformRowValue(Allocator& allocator, SharedPtr<TextShaper> shaper,
                                     Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

Result<void> TransformRowValue::Initialize(TransformRow row,
                                           const TransformRowOptions& options) noexcept {
    if (content_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (row >= TransformRow::Count || !math::IsFinite(options.fontSize) || options.fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    row_ = row;
    SharedPtr<Element> input;
    if (row == TransformRow::Rotation) {
        auto rotator =
            SharedPtr<RotatorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!rotator) {
            return Result<void>::Failure(rotator.Error());
        }

        auto made = rotator.Value()->Initialize(
            options.fontSize,
            {.colorAxisLabels = options.colorAxisLabels, .allowSpin = options.allowSpin});
        if (made) {
            made = rotator.Value()->Vector()->SetSpinDelta(TransformRotationSpinDelta);
        }

        if (!made) {
            return made;
        }

        rotator_ = rotator.Value();
        input = rotator_;
    } else {
        auto vector =
            SharedPtr<VectorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!vector) {
            return Result<void>::Failure(vector.Error());
        }

        VectorInputOptions vectorOptions;
        vectorOptions.componentCount = TransformComponentCount;
        vectorOptions.allowSpin = options.allowSpin;
        vectorOptions.colorAxisLabels = options.colorAxisLabels;
        auto made = vector.Value()->Initialize(options.fontSize, vectorOptions);
        if (made) {
            made = vector.Value()->SetSpinDelta(row == TransformRow::Location
                                                    ? TransformLocationSpinDelta
                                                    : TransformScaleSpinDelta);
        }

        // 위치는 cm로 저장한다(UE 단위 규칙 — 표시는 선택). 배율은 단위가 없다.
        if (made && row == TransformRow::Location && options.displayLocationUnits) {
            NumericUnitOptions units;
            units.underlying = NumericUnit::Centimeters;
            made = vector.Value()->SetUnits(units);
        }

        if (!made) {
            return made;
        }

        vector_ = vector.Value();
        input = vector_;
    }

    if (rotator_) {
        WireRotator();
    } else {
        WireVector();
    }

    // 값 칸 폭(성분 125 × 3)을 고정하거나(채움이면 받은 폭 — 최소 폭은 격자 값 칸 설정) 배율 행은
    // 잠금 버튼을 붙인다(값 칸 안이면).
    auto sized = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto rowStack = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!sized || !rowStack) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = options.fillWidth ? Result<void>::Success()
                                   : sized.Value()->SetWidthOverride(TransformValueWidth);
    if (built) {
        built = sized.Value()->TryAddChild(input);
    }

    if (built && row == TransformRow::Scale) {
        built = BuildLock();
    }

    StackPanel::SlotArgs slots[2] = {{.size = options.fillWidth ? Fill(1) : Auto,
                                      .align = StackAlignment::Center,
                                      .content = sized.Value()},
                                     {.align = StackAlignment::Center, .content = lock_}};
    const bool lockInside = lock_ && options.embedScaleLock;
    if (built) {
        built = rowStack.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(slots, lockInside ? 2u : 1u)});
    }

    if (built) {
        built = TryAddChild(rowStack.Value());
    }

    if (!built) {
        return built;
    }

    content_ = rowStack.Value();
    return Result<void>::Success();
}

void TransformRowValue::WireRotator() noexcept {
    // 회전 행은 RotatorInputBox 콜백으로 잇는다 — 안의 VectorInputBox 처리기를 덮으면 Rotator
    // 콜백이 끊긴다(34.3절).
    rotator_->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            changed_.ExecuteIfBound(component, value);
        }));
    rotator_->SetOnComponentCommitted(
        Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
            [this](uint32 component, double value, SpinCommitReason reason) noexcept {
                committed_.ExecuteIfBound(component, value, reason);
            }));
    rotator_->SetOnBeginSliderMovement(Delegate<void(uint32)>::CreateLambda(
        [this](uint32 component) noexcept { dragBegin_.ExecuteIfBound(component); }));
    rotator_->SetOnEndSliderMovement(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            dragEnd_.ExecuteIfBound(component, value);
        }));
}

void TransformRowValue::WireVector() noexcept {
    vector_->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            changed_.ExecuteIfBound(component, value);
        }));
    vector_->SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [this](uint32 component, double value, SpinCommitReason reason) noexcept {
            committed_.ExecuteIfBound(component, value, reason);
        }));
    vector_->SetOnDragBegin(Delegate<void(uint32)>::CreateLambda(
        [this](uint32 component) noexcept { BeginDrag(component); }));
    vector_->SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            dragging_ = false;
            dragEnd_.ExecuteIfBound(component, value);
        }));
    if (row_ != TransformRow::Scale) {
        return;
    }

    vector_->SetConstrain(VectorInputBox::ConstrainVector::CreateLambda(
        [this](uint32 component, Span<const double> previous, Span<double> next) noexcept {
            Constrain(component, previous, next);
        }));
    // 성분 콜백 뒤 벡터 콜백이 온다(VectorInputBox::HandleComponent) — 비율로 바뀐 다른 축을 그때
    // 알린다.
    vector_->SetOnVectorChanged(Delegate<void(Span<const double>)>::CreateLambda(
        [this](Span<const double> values) noexcept { ReportConstrained(values, {}); }));
    vector_->SetOnVectorCommitted(
        Delegate<void(Span<const double>, SpinCommitReason)>::CreateLambda(
            [this](Span<const double> values, SpinCommitReason reason) noexcept {
                ReportConstrained(values, reason);
            }));
}

void TransformRowValue::BeginDrag(uint32 component) noexcept {
    // 비율 고정 기준을 끌기 시작 값으로 잡는다(UE SliderScaleRatio).
    dragging_ = true;
    for (uint32 i = 0; i < TransformComponentCount; ++i) {
        dragStart_[i] = GetComponent(i).ValueOr(0.0);
    }

    dragBegin_.ExecuteIfBound(component);
}

void TransformRowValue::ReportConstrained(Span<const double> values,
                                          Optional<SpinCommitReason> reason) noexcept {
    if (!constrained_) {
        return;
    }

    const uint32 changedComponent = constrained_.Value();
    constrained_.Reset();
    for (uint32 i = 0; i < values.Size() && i < TransformComponentCount; ++i) {
        if (i == changedComponent) {
            continue;
        }

        if (reason) {
            committed_.ExecuteIfBound(i, values[i], reason.Value());
        } else {
            changed_.ExecuteIfBound(i, values[i]);
        }
    }
}

void TransformRowValue::SetLockIcon(bool locked) noexcept {
    if (!lockIcon_) {
        return;
    }

    if (auto set = lockIcon_->SetStyleBrush(LockBrush(locked)); !set) {
        Log::Warning(LogTransformRow, "The scale lock icon could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

Result<void> TransformRowValue::SetAllowSpin(bool allow) noexcept {
    VectorInputBox* box = Vector();
    if (!box) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return box->SetAllowSpin(allow);
}

Result<void> TransformRowValue::BuildLock() noexcept {
    auto lock = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!lock || !icon) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(TransformLockIconSize);
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = icon.Value()->SetStyleBrush(LockBrush(preserve_));
    if (built) {
        built = lock.Value()->SetCheckBoxStyle(DefaultTransparentCheckBoxStyle());
    }

    if (built) {
        built = lock.Value()->TryAddChild(icon.Value());
    }

    if (built) {
        built = lock.Value()->SetSlotPlacement({.padding = {TransformLockPaddingLeft, 0, 0, 0}});
    }

    if (built) {
        SharedPtr<TextShaper> shaper = shaper_;
        Allocator* allocator = &allocator_;
        built = lock.Value()->SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
            [shaper, allocator]() noexcept -> Result<SharedPtr<Element>> {
                auto label =
                    MakePlainLabel(*allocator, shaper, Text::FromValue(TransformLockToolTip),
                                   DefaultToolTipStyle().text.font.size);
                auto tip = SharedPtr<ToolTip>::TryMake(*allocator, *allocator);
                if (!label || !tip) {
                    return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
                }

                auto constructed = tip.Value()->Construct({.text = label.Value()});
                if (!constructed) {
                    return Result<SharedPtr<Element>>::Failure(constructed.Error());
                }

                return Result<SharedPtr<Element>>::Success(tip.Value());
            }));
    }

    if (!built) {
        return built;
    }

    lock.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([this](CheckState state) noexcept {
            preserve_ = state == CheckState::Checked;
            SetLockIcon(preserve_);
            preserveChanged_.ExecuteIfBound(preserve_);
        }));
    lock_ = lock.Value();
    lockIcon_ = icon.Value();
    return Result<void>::Success();
}

TransformRow TransformRowValue::Row() const noexcept {
    return row_;
}

VectorInputBox* TransformRowValue::Vector() const noexcept {
    return rotator_ ? rotator_->Vector() : vector_.Get();
}

RotatorInputBox* TransformRowValue::Rotator() const noexcept {
    return rotator_.Get();
}

Result<void> TransformRowValue::SetComponent(uint32 component, Optional<double> value) noexcept {
    VectorInputBox* box = Vector();
    if (!box) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (component >= TransformComponentCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return box->SetComponent(component, value);
}

Optional<double> TransformRowValue::GetComponent(uint32 component) const noexcept {
    VectorInputBox* box = Vector();
    if (!box || component >= TransformComponentCount) {
        return {};
    }

    return box->Component(component);
}

Result<void> TransformRowValue::SetPreserveScaleRatio(bool preserve) noexcept {
    if (row_ != TransformRow::Scale || !lock_) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (preserve_ == preserve) {
        return Result<void>::Success();
    }

    preserve_ = preserve;
    auto set = lock_->SetState(preserve ? CheckState::Checked : CheckState::Unchecked);
    SetLockIcon(preserve);
    return set;
}

bool TransformRowValue::IsPreserveScaleRatio() const noexcept {
    return preserve_;
}

SharedPtr<CheckBox> TransformRowValue::ScaleLock() const noexcept {
    return lock_;
}

void TransformRowValue::SetOnPreserveScaleRatioChanged(Delegate<void(bool)>&& callback) noexcept {
    preserveChanged_ = Move(callback);
}

void TransformRowValue::SetOnComponentChanged(Delegate<void(uint32, double)>&& callback) noexcept {
    changed_ = Move(callback);
}

void TransformRowValue::SetOnComponentCommitted(
    Delegate<void(uint32, double, SpinCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void TransformRowValue::SetOnDragBegin(Delegate<void(uint32)>&& callback) noexcept {
    dragBegin_ = Move(callback);
}

void TransformRowValue::SetOnDragEnd(Delegate<void(uint32, double)>&& callback) noexcept {
    dragEnd_ = Move(callback);
}

void TransformRowValue::Constrain(uint32 component, Span<const double> previous,
                                  Span<double> next) noexcept {
    if (!preserve_ || component >= next.Size()) {
        return;
    }

    if (dragging_) {
        // 끄는 동안: 끌기 시작 때의 비율로 맞춘다(0을 지나도 비율을 잃지 않는다).
        const double base = dragStart_[component];
        if (math::Abs(base) <= TransformScaleRatioEpsilon) {
            return;
        }

        for (uint32 i = 0; i < next.Size(); ++i) {
            if (i != component) {
                next[i] = next[component] * (dragStart_[i] / base);
            }
        }

        constrained_ = component;
        return;
    }

    // 글자 확정: 새 값 / 옛 값 비율을 곱한다. 옛 값이 거의 0이면 고치지 않는다.
    const double old = previous[component];
    if (math::Abs(old) <= TransformScaleRatioEpsilon) {
        return;
    }

    const double factor = next[component] / old;
    for (uint32 i = 0; i < next.Size(); ++i) {
        if (i != component) {
            next[i] = previous[i] * factor;
        }
    }

    constrained_ = component;
}

Vec2 TransformRowValue::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> TransformRowValue::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_) {
        return Result<void>::Success();
    }

    return content_->ArrangeIfNeeded(GetGeometry().MakeChild(geometry.size, {}, {}, {}));
}

} // namespace rocks::ui
