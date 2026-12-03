#include <ToolElements/Inputs/TransformRowValue.h>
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
    VectorInputBox* box = nullptr;
    if (row == TransformRow::Rotation) {
        auto rotator =
            SharedPtr<RotatorInputBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!rotator) {
            return Result<void>::Failure(rotator.Error());
        }

        auto made = rotator.Value()->Initialize(
            options.fontSize,
            {.colorAxisLabels = options.colorAxisLabels, .allowSpin = options.allowSpin});
        if (!made) {
            return made;
        }

        rotator_ = rotator.Value();
        box = rotator_->Vector();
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
        box = vector_.Get();
        input = vector_;
    }

    box->SetOnComponentChanged(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            changed_.ExecuteIfBound(component, value);
        }));
    box->SetOnComponentCommitted(Delegate<void(uint32, double, SpinCommitReason)>::CreateLambda(
        [this](uint32 component, double value, SpinCommitReason reason) noexcept {
            committed_.ExecuteIfBound(component, value, reason);
        }));
    box->SetOnDragBegin(Delegate<void(uint32)>::CreateLambda([this](uint32 component) noexcept {
        // 비율 고정 기준을 끌기 시작 값으로 잡는다(UE SliderScaleRatio).
        dragging_ = true;
        for (uint32 i = 0; i < TransformComponentCount; ++i) {
            dragStart_[i] = GetComponent(i).ValueOr(0.0);
        }

        dragBegin_.ExecuteIfBound(component);
    }));
    box->SetOnDragEnd(Delegate<void(uint32, double)>::CreateLambda(
        [this](uint32 component, double value) noexcept {
            dragging_ = false;
            dragEnd_.ExecuteIfBound(component, value);
        }));
    if (row == TransformRow::Scale) {
        vector_->SetConstrain(VectorInputBox::ConstrainVector::CreateLambda(
            [this](uint32 component, Span<const double> previous, Span<double> next) noexcept {
                Constrain(component, previous, next);
            }));
    }

    // 값 칸 폭(성분 125 × 3)을 고정하고, 배율 행은 잠금 버튼을 붙인다.
    auto sized = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto rowStack = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!sized || !rowStack) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto built = sized.Value()->SetWidthOverride(TransformValueWidth);
    if (built) {
        built = sized.Value()->TryAddChild(input);
    }

    if (built && row == TransformRow::Scale) {
        built = BuildLock();
    }

    StackPanel::SlotArgs slots[2] = {{.align = StackAlignment::Center, .content = sized.Value()},
                                     {.align = StackAlignment::Center, .content = lock_}};
    if (built) {
        built = rowStack.Value()->Construct(
            {.slots = Span<const StackPanel::SlotArgs>(slots, lock_ ? 2u : 1u)});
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
        TextShaper* shaper = shaper_.Get();
        Allocator* allocator = &allocator_;
        built = lock.Value()->SetToolTipFactory(Element::ToolTipFactory::CreateLambda(
            [shaper, allocator]() noexcept -> Result<SharedPtr<Element>> {
                auto label = MakePlainLabel(*allocator, *shaper, TransformLockToolTip,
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

    Frame* iconFrame = icon.Value().Get();
    lock.Value()->SetOnChanged(
        Delegate<void(CheckState)>::CreateLambda([this, iconFrame](CheckState state) noexcept {
            preserve_ = state == CheckState::Checked;
            (void)iconFrame->SetStyleBrush(LockBrush(preserve_));
            preserveChanged_.ExecuteIfBound(preserve_);
        }));
    lock_ = lock.Value();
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
    if (auto* icon = lock_->ChildAt(0)) {
        (void)StaticElementCast<Frame>(*icon).SetStyleBrush(LockBrush(preserve));
    }

    return set;
}

bool TransformRowValue::IsPreserveScaleRatio() const noexcept {
    return preserve_;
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
