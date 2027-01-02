#include <ToolElements/PropertyGrid/PropertyGridColumns.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

// 한 열이 사라지지 않게 하는 비율 범위다.
constexpr float MinimumColumnRatio = 0.05f;
constexpr float MaximumColumnRatio = 0.95f;

} // namespace

float PropertyGridColumns::ValueRatio() const noexcept {
    return valueRatio_;
}

void PropertyGridColumns::SetValueRatio(float ratio) noexcept {
    const float next = math::IsFinite(ratio)
                           ? math::Clamp(ratio, MinimumColumnRatio, MaximumColumnRatio)
                           : PropertyGridValueColumnRatio;
    if (next != valueRatio_) {
        valueRatio_ = next;
        Changed();
    }
}

float PropertyGridColumns::MinRightWidth() const noexcept {
    return minRightWidth_;
}

void PropertyGridColumns::SetMinRightWidth(float width) noexcept {
    minRightWidth_ = math::IsFinite(width) ? math::Max(width, PropertyGridRightColumnMinWidth)
                                           : PropertyGridRightColumnMinWidth;
    SetRightWidth(rightWidth_);
}

float PropertyGridColumns::RightWidth() const noexcept {
    return rightWidth_;
}

void PropertyGridColumns::SetRightWidth(float width) noexcept {
    const float next = math::IsFinite(width) ? math::Max(width, minRightWidth_) : minRightWidth_;
    if (next != rightWidth_) {
        rightWidth_ = next;
        Changed();
    }
}

Optional<usize> PropertyGridColumns::HoveredHandle() const noexcept {
    return hovered_;
}

void PropertyGridColumns::SetHoveredHandle(Optional<usize> handle) noexcept {
    if (handle != hovered_) {
        hovered_ = handle;
        Changed();
    }
}

void PropertyGridColumns::SetOnChanged(Delegate<void()>&& callback) noexcept {
    changed_ = Move(callback);
}

void PropertyGridColumns::Changed() noexcept {
    changed_.ExecuteIfBound();
}

} // namespace rocks::ui
