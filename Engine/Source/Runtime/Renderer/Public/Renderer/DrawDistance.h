#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// 인스턴스 그리기 거리 판정이다(Docs/Design/Renderer 53.5절 FU5, UE SceneVisibility.cpp
// FrustumCull). 거리는 카메라에서 bounds 중심까지다.
//
// 사용 예:
//   const render::DrawDistanceRange range{100.0, 5000.0};
//   if (!render::IsWithinDrawDistance(offset, range, view.viewDistanceScale)) { ... }  // 뺀다
namespace rocks::render {

// 그리기 거리 범위(cm)다. 0은 그쪽 한도가 없다는 뜻이다.
struct DrawDistanceRange {
    double minimum = 0.0;
    double maximum = 0.0;

    constexpr bool IsUnlimited() const noexcept {
        return minimum <= 0.0 && maximum <= 0.0;
    }

    bool operator==(const DrawDistanceRange&) const noexcept = default;
};

// offset(카메라 → bounds 중심)이 범위 × scale 안인가다. 경계는 안이다.
constexpr bool IsWithinDrawDistance(const Vec3d& offset, const DrawDistanceRange& range,
                                    double scale) noexcept {
    const double squared = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
    const double minimum = range.minimum * scale;
    const double maximum = range.maximum * scale;
    return (range.maximum <= 0.0 || squared <= maximum * maximum) &&
           (range.minimum <= 0.0 || squared >= minimum * minimum);
}

} // namespace rocks::render
