#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <UiWorld/WorldWidgetPlayerView.h>

namespace rocks::ui {

bool WorldWidgetPlayerView::IsValid() const noexcept {
    return viewProjection.IsFinite() && origin.IsFinite() && rectMin.IsFinite() &&
           rectSize.IsFinite() && rectSize.x > 0 && rectSize.y > 0;
}

bool WorldWidgetPlayerView::MightSee(const ComponentBounds& bounds) const noexcept {
    constexpr uint32 CornerCount = 8;
    // 여덟 꼭짓점이 모두 같은 면의 바깥이면 상자도 바깥이다.
    bool allLeft = true, allRight = true, allBelow = true, allAbove = true, allBehind = true;
    for (uint32 corner = 0; corner < CornerCount; ++corner) {
        const Vec3d at =
            bounds.origin + Vec3d((corner & 1) != 0 ? bounds.boxExtent.x : -bounds.boxExtent.x,
                                  (corner & 2) != 0 ? bounds.boxExtent.y : -bounds.boxExtent.y,
                                  (corner & 4) != 0 ? bounds.boxExtent.z : -bounds.boxExtent.z);
        const auto clip = viewProjection.TransformVector4({at.x, at.y, at.z, 1});
        if (!clip.IsFinite()) {
            return true;
        }

        allLeft = allLeft && clip.x < -clip.w;
        allRight = allRight && clip.x > clip.w;
        allBelow = allBelow && clip.y < -clip.w;
        allAbove = allAbove && clip.y > clip.w;
        allBehind = allBehind && clip.w <= 0;
    }

    return !allLeft && !allRight && !allBelow && !allAbove && !allBehind;
}

} // namespace rocks::ui
