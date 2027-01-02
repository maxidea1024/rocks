#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantValueLayer.h"

#include "PlantPointPicking.h"
#include "PlantPreviewDrawing.h"
#include "PlantValueText.h"

#include <Core/Move.h>

namespace rocks::plant {

PlantValueLayer::PlantValueLayer(Allocator& allocator) noexcept
    : allocator_(allocator), points_(allocator), labels_(allocator) {
}

Result<void> PlantValueLayer::Build(const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto overlay = SharedPtr<PlantValueOverlay>::TryMake(allocator_, allocator_, shaper);
    if (!overlay) {
        return Result<void>::Failure(overlay.Error());
    }

    overlay_ = Move(overlay.Value());
    return Result<void>::Success();
}

void PlantValueLayer::Clear() noexcept {
    points_.Clear();
    inView_ = 0;
    if (overlay_) {
        overlay_->SetLabels({}, 0, 1.0f);
        overlay_->SetBar({}, 0);
    }
}

Result<void> PlantValueLayer::Draw(const PlantValueFrame& frame,
                                   editor::SceneViewElements& out) noexcept {
    const bool hasValue = frame.value != PlantPreviewValue::None && !frame.lines.IsEmpty();
    const bool hasText = display.hasText && hasValue;
    const bool hasSpheres = display.hasSpheres && hasValue;
    const bool hasArrows =
        display.direction != PlantPreviewDirection::None && !frame.directions.IsEmpty();
    if (overlay_) {
        overlay_->SetBar(hasValue ? Optional<PlantValueRange>(frame.range)
                                  : Optional<PlantValueRange>(),
                         PlantValueDigits(frame.value));
    }

    points_.Clear();
    inView_ = 0;
    if (frame.projection != nullptr && (hasText || hasSpheres || hasArrows)) {
        auto inView =
            PickPlantPoints(frame.lines, *frame.projection, PlantValueDisplay::MaxPoints, points_);
        if (!inView) {
            return Result<void>::Failure(inView.Error());
        }

        inView_ = inView.Value();
    }

    labels_.Clear();
    Result<void> drawn = hasText ? ShowText(frame) : Result<void>::Success();
    if (overlay_) {
        overlay_->SetLabels(labels_.View(), PlantValueDigits(frame.value), frame.dpiScale);
    }

    if (drawn && hasSpheres) {
        drawn = DrawPlantValueSpheres(points_.View(), frame, out);
    }

    if (drawn && hasArrows) {
        drawn = DrawPlantDirections(points_.View(), frame, display.direction, out);
    }

    return drawn;
}

Result<void> PlantValueLayer::ShowText(const PlantValueFrame& frame) noexcept {
    if (auto sized = labels_.TryReserve(points_.Size()); !sized) {
        return sized;
    }

    const auto value = static_cast<usize>(frame.value);
    for (const PlantPickedPoint& point : points_) {
        (void)labels_.TryPushBack(
            {.value = frame.values[point.line].amounts[value], .pixel = point.pixel});
    }

    return Result<void>::Success();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
