#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::render {

// 어떤 거리 앞에 있는 구름이다(CutVolumetricCloudColumn).
struct VolumetricCloudColumnCut {
    // 휘도(공중 원근 전)와 투과율(멈춤 문턱 전)이다.
    Vec3d luminance;
    Vec3d transmittance{1.0, 1.0, 1.0};
    // 공중 원근과 안개를 읽을 거리(cm)다. 자른 거리보다 멀지 않다.
    double aerialDistanceCm = 0.0;
    // 소멸이 있는 표본을 지났는가다. 거짓이면 공중 원근을 덮지 않는다.
    bool hasMedium = false;
};

} // namespace rocks::render
