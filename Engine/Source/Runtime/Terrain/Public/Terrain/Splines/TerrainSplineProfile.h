#pragma once

namespace rocks {

// spline 곡선 하나의 폭, 감쇠, roll의 두 끝 값이다(Docs/Design/Terrain 8.12.2절 — UE
// LandscapeSplineRaster::Pointify의 인자). 사이는 코사인으로 보간한다. 길이는 곡선 좌표의 단위다.
//
// 사용 예:
//   TerrainSplineProfile profile;
//   profile.startWidth = profile.endWidth = 200.0f;
//   SampleTerrainSplineCurve(curve, 20, profile, points);
struct TerrainSplineProfile {
    // 가운데에서 좌우 끝까지의 거리다(높이와 칠).
    float startWidth = 0.0f;
    float endWidth = 0.0f;
    float startLayerWidth = 0.0f;
    float endLayerWidth = 0.0f;

    // 좌우 끝에서 감쇠가 끝나는 자리까지의 거리다(높이와 칠).
    float startLeftFalloff = 0.0f;
    float endLeftFalloff = 0.0f;
    float startRightFalloff = 0.0f;
    float endRightFalloff = 0.0f;
    float startLeftLayerFalloff = 0.0f;
    float endLeftLayerFalloff = 0.0f;
    float startRightLayerFalloff = 0.0f;
    float endRightLayerFalloff = 0.0f;

    // 도(degree)다.
    float startRollDegrees = 0.0f;
    float endRollDegrees = 0.0f;

    // 곡선 key 0–1에서 끝 감쇠가 차지하는 비율이다. 0이면 그 끝에 감쇠가 없다. 합이 1을 넘으면
    // 합으로 나눠 겹치지 않게 한다.
    float startFalloffFraction = 0.0f;
    float endFalloffFraction = 0.0f;
};

} // namespace rocks
