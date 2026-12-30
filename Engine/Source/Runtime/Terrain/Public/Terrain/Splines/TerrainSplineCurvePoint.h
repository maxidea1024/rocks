#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// spline 곡선을 나눈 점 하나와 그 좌우의 자리다(Docs/Design/Terrain 8.12.2절 — UE
// FLandscapeSplineInterpPoint). 이웃한 두 점 사이가 래스터와 그리기의 단위다. 자리는 spline
// component의 좌표다.
struct TerrainSplineCurvePoint {
    Vec3d center;
    // 높이를 그대로 따르는 폭의 좌우 끝과, 감쇠가 끝나는 자리다.
    Vec3d left;
    Vec3d right;
    Vec3d falloffLeft;
    Vec3d falloffRight;
    // 칠의 같은 네 자리다.
    Vec3d layerLeft;
    Vec3d layerRight;
    Vec3d layerFalloffLeft;
    Vec3d layerFalloffRight;
    // 곡선 끝에서의 감쇠 값이다. 0이면 끝이고 1 이상이면 감쇠가 없다.
    float startEndFalloff = 1.0f;

    // 가운데와 감쇠의 끝 네 자리가 유한한지다. 안쪽 자리는 그 사이에 있다.
    bool HasFiniteEdges() const noexcept {
        return center.IsFinite() && falloffLeft.IsFinite() && falloffRight.IsFinite() &&
               layerFalloffLeft.IsFinite() && layerFalloffRight.IsFinite();
    }
};

} // namespace rocks
