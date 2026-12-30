#include "AnimationBlendGridFields.h"

#include "../EditorAnimationLog.h"
#include "AnimationBlendGridSource.h"
#include "AnimationBlendGridTexts.h"

#include <Animation/Blend/AnimationBlendValidation.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace animation_blend_grid_fields {

// 보이는 소수 자릿수의 상한과, 그 자릿수에서 같은 값이다.
constexpr int32 FieldDigits = 6;
constexpr double SameValueTolerance = 1.0e-6;
// 칸의 폭(UI 단위)이다. 값이 바뀌어도 줄이 흔들리지 않는다.
constexpr float FieldWidth = 96.0f;

// 표본은 float로 저장한다. 저장하면 같아질 값도 같은 값이다.
bool IsSame(double left, double right) noexcept {
    return math::Abs(left - right) <= SameValueTolerance ||
           static_cast<float>(left) == static_cast<float>(right);
}

} // namespace animation_blend_grid_fields

AnimationBlendGridFields::AnimationBlendGridFields(Allocator& allocator,
                                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : StackPanel(allocator, ui::StackDirection::Horizontal), allocator_(allocator),
      shaper_(Move(shaper)) {
}

AnimationBlendGridFields::~AnimationBlendGridFields() noexcept {
    if (draggedAxis_) {
        source_->EndEdit(false);
    }
}

Result<void> AnimationBlendGridFields::Initialize(float fontSize, const ui::Platform& platform,
                                                  const Optional<uint32>& onlyAxis) noexcept {
    if (fontSize_ > 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !(fontSize > 0) || !math::IsFinite(fontSize) ||
        (onlyAxis && *onlyAxis >= AnimationBlendGridAxes)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = fontSize;
    for (uint32 axis = 0; axis < AnimationBlendGridAxes; ++axis) {
        if (onlyAxis && *onlyAxis != axis) {
            continue;
        }

        if (auto made = MakeField(axis, platform, onlyAxis.HasValue()); !made) {
            return made;
        }
    }

    // 곡선 키의 칸과 같은 모양의 묶음이다.
    if (auto spaced = SetSpacing(FindMetric(ui::CurveKeyFieldsSpacingMetric)); !spaced) {
        return spaced;
    }

    SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

Result<void> AnimationBlendGridFields::MakeField(uint32 axis, const ui::Platform& platform,
                                                 bool isOnly) noexcept {
    using namespace animation_blend_grid_fields;
    auto box = SharedPtr<ui::NumericEntryBox>::TryMake(allocator_, allocator_, shaper_, platform);
    auto label = ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(StringView()), fontSize_);
    if (!box || !label) {
        return Result<void>::Failure(!box ? box.Error() : label.Error());
    }

    ui::NumericEntryBox& entry = *box.Value();
    auto ready = entry.Initialize(fontSize_, true);
    if (ready) {
        ready = entry.SetFractionalDigits(0, FieldDigits);
    }

    if (ready && !isOnly) {
        ready = entry.SetLabel(label.Value(), ui::NumericLabelLocation::Outside);
    }

    if (ready) {
        ready = entry.Spin()->SetMinDesiredWidth(FieldWidth);
    }

    if (ready) {
        ready = TryAddSlot(box.Value(), isOnly ? ui::Fill(1) : ui::Auto);
    }

    if (!ready) {
        return ready;
    }

    entry.SetOnDragBegin(
        Delegate<void()>::CreateLambda([this, axis]() noexcept { BeginDrag(axis); }));
    entry.SetOnValueChanged(Delegate<void(double)>::CreateLambda(
        [this, axis](double value) noexcept { Drag(axis, value); }));
    entry.SetOnDragEnd(Delegate<void(double)>::CreateLambda([this, axis](double value) noexcept {
        Drag(axis, value);
        EndDrag(true);
        // 열지 못했거나 먼저 취소한 끌기에서도 칸의 수는 움직였다.
        Refresh();
    }));
    // 취소하면 칸이 처음 값을 다시 알리기 전에 묶음을 되돌린다. 처음 값을 옮기기로 다시 넣으면
    // 범위 밖이던 표본이 움직인다.
    entry.Spin()->SetOnDragCanceled(
        Delegate<void()>::CreateLambda([this]() noexcept { EndDrag(false); }));
    entry.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [this, axis](double value, ui::SpinCommitReason reason) noexcept {
            Commit(axis, value, reason);
        }));
    fields_[axis] = {.box = box.Value(),
                     .label = isOnly ? SharedPtr<ui::TextLabel>{} : label.Value()};
    return Result<void>::Success();
}

ui::NumericEntryBox* AnimationBlendGridFields::Box(uint32 axis) const noexcept {
    return axis < AnimationBlendGridAxes ? fields_[axis].box.Get() : nullptr;
}

void AnimationBlendGridFields::SetOnMoveRefused(RefusedHandler&& handler) noexcept {
    onRefused_ = Move(handler);
}

void AnimationBlendGridFields::ApplyStyles(const ui::UiHostServices& host) noexcept {
    if (auto spaced = SetSpacing(host.Metric(ui::CurveKeyFieldsSpacingMetric)); !spaced) {
        Log::Warning(LogEditorAnimation,
                     "The spacing of the blend sample fields could not be applied: {Error}",
                     ErrorCodeName(spaced.Error()));
    }
}

void AnimationBlendGridFields::Show(AnimationBlendGridSource* source,
                                    const Optional<uint32>& sample) noexcept {
    const Optional<uint32> next = source != nullptr ? sample : Optional<uint32>{};
    const bool isSame = source == source_ && next == sample_;
    if (draggedAxis_) {
        // 끄는 칸은 그 칸의 값이 먼저다. 붙인 값을 넣으면 조금씩 끄는 동안 움직이지 않는다.
        if (isSame && CurrentValue(*draggedAxis_)) {
            return;
        }

        CancelDrag();
    }

    source_ = source;
    sample_ = next;
    Refresh(!isSame);
}

Optional<double> AnimationBlendGridFields::CurrentValue(uint32 axis) const noexcept {
    if (source_ == nullptr || !sample_) {
        return {};
    }

    const Span<const AnimationBlendSample> samples = source_->Samples();
    const usize axes = source_->Axes().Size();
    if (*sample_ >= samples.Size() || axis >= axes || axes > AnimationBlendGridAxes) {
        return {};
    }

    const Vec2 position = samples[*sample_].position;
    return static_cast<double>(axis == 0 ? position.x : position.y);
}

void AnimationBlendGridFields::Refresh(bool isOther) noexcept {
    const bool shows = CurrentValue(0).HasValue();
    SetVisibility(shows ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!shows) {
        return;
    }

    for (uint32 axis = 0; axis < AnimationBlendGridAxes; ++axis) {
        if (!fields_[axis].box) {
            continue;
        }

        if (auto shown = RefreshField(axis, isOther); !shown) {
            Log::Warning(LogEditorAnimation,
                         "A blend sample field could not show its value: {Error}",
                         ErrorCodeName(shown.Error()));
        }
    }
}

Result<void> AnimationBlendGridFields::RefreshField(uint32 axis, bool isOther) noexcept {
    ui::NumericEntryBox& box = *fields_[axis].box;
    const Span<const AnimationBlendAxis> axes = source_->Axes();
    const bool hasAxis = axis < axes.Size() && axes.Size() <= AnimationBlendGridAxes;
    box.SetVisibility(hasAxis ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!hasAxis) {
        return Result<void>::Success();
    }

    // 범위를 쓸 수 없는 축에서는 값만 보인다.
    const bool isUsable = HasUsableAnimationBlendRange(axes[axis]);
    box.SetEnabled(isUsable);
    Result<void> shown = Result<void>::Success();
    if (fields_[axis].label) {
        shown = ui::BindPlainLabel(*fields_[axis].label, shaper_,
                                   AnimationBlendAxisTitle(*source_, axis), fontSize_);
    }

    if (shown && isUsable) {
        shown = box.SetSliderRange(static_cast<double>(axes[axis].min),
                                   static_cast<double>(axes[axis].max));
    }

    if (!shown) {
        return shown;
    }

    Optional<double> value = CurrentValue(axis);
    if (value && !math::IsFinite(*value)) {
        value.Reset();
    }

    // 칸의 수가 아니라 소스의 값과 견준다. 칸은 치는 동안 앞의 값을 그대로 갖고 있다.
    const bool reverts = isOther || !(fields_[axis].shown == value);
    fields_[axis].shown = value;
    shown = box.SetValue(value);
    // 치는 중이어도 값이 밖에서 바뀌었으면 옛 글자를 버린다. 남기면 초점을 잃을 때 옛 값을 쓴다.
    return shown && reverts ? box.RevertText() : Move(shown);
}

Result<void> AnimationBlendGridFields::MoveTo(uint32 axis, double value) noexcept {
    // 고치는 축만 옮긴다. 다른 축의 값이 틀려 있어도 옮길 수 있다.
    const float at = static_cast<float>(value);
    return source_->MoveSample({.sample = *sample_,
                                .position = axis == 0 ? Vec2{at, 0} : Vec2{0, at},
                                .movesX = axis == 0,
                                .movesY = axis == 1});
}

void AnimationBlendGridFields::BeginDrag(uint32 axis) noexcept {
    const Optional<double> now = CurrentValue(axis);
    if (draggedAxis_ || !now || !source_->BeginEdit(AnimationBlendMoveSampleText)) {
        return;
    }

    draggedAxis_ = axis;
    dragStart_ = *now;
}

void AnimationBlendGridFields::Drag(uint32 axis, double value) noexcept {
    // 끌지 않을 때의 바뀜은 글자를 치는 중이거나 확정에 딸린 것이다.
    if (!(draggedAxis_ == Optional<uint32>(axis)) || !CurrentValue(axis)) {
        return;
    }

    auto moved = MoveTo(axis, PlaceAnimationBlendValue(source_->Axes()[axis], value, false));
    // 다른 표본과 겹치는 자리는 지나간다. 마지막으로 옮길 수 있던 자리에 머문다.
    if (!moved && moved.Error() != ErrorCode::AlreadyExists) {
        Log::Warning(LogEditorAnimation, "The blend sample could not be moved: {Error}",
                     ErrorCodeName(moved.Error()));
    }
}

void AnimationBlendGridFields::EndDrag(bool apply) noexcept {
    using animation_blend_grid_fields::IsSame;
    if (!draggedAxis_) {
        return;
    }

    const Optional<double> now = CurrentValue(*draggedAxis_);
    draggedAxis_.Reset();
    // 제자리에 놓으면 실행 취소에 빈 단계를 남기지 않는다.
    source_->EndEdit(apply && now && !IsSame(*now, dragStart_));
    Refresh();
}

void AnimationBlendGridFields::CancelDrag() noexcept {
    const uint32 axis = *draggedAxis_;
    EndDrag(false);
    // 놓지 않으면 남은 끌기가 칸의 수를 계속 바꾼다. 묶음은 이미 닫혀 표본은 움직이지 않는다.
    if (ui::Application* app = ui::Application::Find(*this)) {
        app->ReleasePointerCaptures(*fields_[axis].box->Spin());
    }
}

void AnimationBlendGridFields::Commit(uint32 axis, double value,
                                      ui::SpinCommitReason reason) noexcept {
    using animation_blend_grid_fields::IsSame;
    // 끌기의 끝에 오는 확정은 EndDrag가 맡는다. 취소한 끌기에서도 온다.
    if (draggedAxis_ || reason == ui::SpinCommitReason::Spin) {
        return;
    }

    // 보일 수 없는 값이면 칸이 비어 있다. 칸을 떠나며 오는 확정은 그 전에 보이던 수다.
    const Optional<double> now = CurrentValue(axis);
    if (!now || (!fields_[axis].shown && reason == ui::SpinCommitReason::FocusLost)) {
        return;
    }

    // 칸에 들어갔다 나오기만 해도 확정이 온다. 범위 밖의 값도 그대로면 고치지 않는다.
    Result<void> moved = Result<void>::Success();
    if (!IsSame(value, *now)) {
        const AnimationBlendAxis& shown = source_->Axes()[axis];
        // 붙는 축에서 화살표 키의 작은 단계는 제자리로 다시 붙는다. 눈금 한 줄을 간다.
        const bool steps = reason == ui::SpinCommitReason::ArrowKey && shown.snapToGrid;
        const double placed = steps ? StepAnimationBlendValue(shown, *now, value > *now)
                                    : PlaceAnimationBlendValue(shown, value, false);
        if (!IsSame(placed, *now)) {
            if (source_->BeginEdit(AnimationBlendMoveSampleText)) {
                moved = MoveTo(axis, placed);
                source_->EndEdit(moved.IsOk());
            } else {
                moved = Result<void>::Failure(ErrorCode::Busy);
            }
        }
    }

    // 자르거나 붙인 값, 또는 앞의 값을 다시 보인다.
    Refresh();
    if (!moved) {
        onRefused_.ExecuteIfBound(moved.Error());
    }
}

} // namespace rocks::editor
