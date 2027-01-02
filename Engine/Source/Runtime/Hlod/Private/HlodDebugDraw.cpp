#include "HlodDebugDraw.h"

#include <Core/Math/Color.h>
#include <World/Debug/DebugDraw.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::detail {

namespace {

Color HlodStandInColor(HlodStandInState state) noexcept {
    switch (state) {
    case HlodStandInState::Hidden:
        return Color(128, 128, 128);
    case HlodStandInState::Preparing:
        return Color(255, 255, 0);
    case HlodStandInState::Shown:
        return Color(0, 255, 0);
    }

    return Color(255, 255, 255);
}

} // namespace

void DrawHlodStandIn(World& world, const PrimitiveComponent& component,
                     HlodStandInState state) noexcept {
    const ComponentBounds bounds = component.Bounds();
    DrawDebugBox(world, bounds.origin, bounds.boxExtent, HlodStandInColor(state));
}

void DrawHeldCell(World& world, const Box<double>& contentBounds) noexcept {
    DrawDebugBox(world, (contentBounds.min + contentBounds.max) * 0.5,
                 (contentBounds.max - contentBounds.min) * 0.5, Color(255, 0, 0));
}

} // namespace rocks::detail
