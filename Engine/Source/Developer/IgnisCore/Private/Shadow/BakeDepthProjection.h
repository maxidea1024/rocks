#pragma once

#include <Core/Math/Matrix4.h>
#include <IgnisCore/Estimate/BakeRay.h>
#include <IgnisCore/Scene/BakeLight.h>

#include "../Scene/BakeBox.h"

namespace rocks::ignis {

// 광원 하나의 정적 그림자 깊이 맵이 장면을 보는 법이다(Docs/Design/Ignis 14.11.10절 — UE GPU
// Lightmass Lights.cpp RenderStaticShadowDepthMap·StaticShadowDepthMap.usf). 결정적 부동소수점
// 상태에서 쓴다.
//
// - Directional: 중요 범위를 감싼 광원 공간 상자의 앞면에서 뒷면으로 나란히 본다.
// - Spot: 광원에서 원뿔 끝의 평면으로 본다.
// - Point·Rect: 광원에서 모든 방향(위도·경도)으로 본다.
class BakeDepthProjection {
public:
    // importance는 BakeImportanceBox 값이다(directional만 쓴다).
    BakeDepthProjection(const BakeLight& light, const BakeBox& importance) noexcept;

    uint32 Width() const noexcept {
        return width_;
    }

    uint32 Height() const noexcept {
        return height_;
    }

    // 칸 (x, y)의 광선이다. 맵의 깊이는 닿은 거리 / maxDistance다.
    BakeRay RayAt(uint32 x, uint32 y) const noexcept;

    // World(cm) → 맵 공간 행렬이다. origin은 장면 원점이다. 위도·경도 맵은 단위 행렬이다.
    Mat4d WorldToLight(const Vec3d& origin) const noexcept;

private:
    void FitDirectional(const BakeBox& importance) noexcept;
    void FitSpot(const BakeLight& light) noexcept;
    // 원하는 크기(texel)를 한 변과 전체의 상한에 맞춘다.
    void SetSize(double width, double height) noexcept;

    BakeLightType type_;
    // 깊이 방향은 axisZ_다.
    Vec3d axisX_;
    Vec3d axisY_;
    Vec3d axisZ_;
    Vec3d position_;
    // 광원 공간의 범위다. spot은 끝 평면의 x·y와 [0, 감쇠 반지름]이다.
    Vec3d low_;
    Vec3d high_;
    uint32 width_ = 0;
    uint32 height_ = 0;
};

} // namespace rocks::ignis
