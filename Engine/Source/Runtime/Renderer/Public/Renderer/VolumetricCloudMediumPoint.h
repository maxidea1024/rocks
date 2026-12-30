#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::render {

// 구름 매질을 읽는 점 하나다. 추적 셰이더가 머티리얼에 주는 volume 공급 값과 같다
// (VolumetricCloudTrace.rsf의 VolumetricCloudUpdate).
struct VolumetricCloudMediumPoint {
    // world 위치(cm)다.
    Vec3d worldCm;
    // 그림자 표본 거리(cm)다. 주 행진은 0, 그림자·지면은 그 거리, 그림자 맵은 층 진입점부터의
    // 거리다.
    double shadowDistanceCm = 0.0;
    // 빈 공간 건너뛰기 구의 반지름(cm)이다. 주 행진만 0보다 크다.
    double skippingRadiusCm = 0.0;
    // 행성 표면부터의 고도, 층 바닥부터의 고도(cm), 층 안 정규 고도([0, 1]로 자름)다.
    double altitudeCm = 0.0;
    double altitudeInLayerCm = 0.0;
    double normAltitude = 0.0;
};

} // namespace rocks::render
