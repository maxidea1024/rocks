// 원 높이 패치(Docs/Design/Terrain 15.5절 — UE LandscapeCircleHeightPatch.cpp).
#include <Terrain/Patches/TerrainCircleHeightPatch.generated.h>
#include <Terrain/Patches/TerrainCircleHeightPatch.h>
#include <World/ComponentValueChecks.h>

namespace rocks {

TerrainCircleHeightPatch::TerrainCircleHeightPatch(Allocator& allocator) noexcept
    : TerrainPatchComponent(allocator) {
}

Result<void> TerrainCircleHeightPatch::SetRadius(float radius) noexcept {
    if (!component_checks::NonNegative(radius)) {
        return component_checks::Invalid();
    }

    return radius_ == radius ? Result<void>::Success() : AssignRadius(radius);
}

Result<void> TerrainCircleHeightPatch::SetFalloff(float falloff) noexcept {
    if (!component_checks::NonNegative(falloff)) {
        return component_checks::Invalid();
    }

    return falloff_ == falloff ? Result<void>::Success() : AssignFalloff(falloff);
}

Result<void> TerrainCircleHeightPatch::SetEditsVisibility(bool editVisibility) noexcept {
    return editVisibility_ == editVisibility ? Result<void>::Success()
                                             : AssignEditVisibility(editVisibility);
}

Result<void> TerrainCircleHeightPatch::SetRadiusExclusive(bool exclusive) noexcept {
    return exclusiveRadius_ == exclusive ? Result<void>::Success()
                                         : AssignExclusiveRadius(exclusive);
}

} // namespace rocks
