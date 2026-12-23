#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

// 광선 하나가 지나는 구름이다(TraceVolumetricCloudColumn). 끝까지 쌓은 값과, 구간 배열 안에서 이
// 광선의 몫이 있는 자리를 갖는다. CutVolumetricCloudColumn이 임의의 거리 앞의 구름을 돌려준다.
struct VolumetricCloudColumn {
    // 구간 배열의 [first, first + count)다.
    usize first = 0;
    uint32 count = 0;
    // 층과 만나 추적했는가다. 거짓이면 나머지는 빈 구름이다.
    bool isTraced = false;
    // 표본 간격(cm), 간격 안의 표본 자리([0, 1]), 추적 구간(cm)이다.
    double stepCm = 0.0;
    double jitter = 0.0;
    double tMinCm = 0.0;
    double tMaxCm = 0.0;
    // 끝까지 쌓은 휘도(공중 원근 전), 투과율(멈춤 문턱 전), tAP의 가중 합 둘이다.
    Vec3d luminance;
    Vec3d transmittance{1.0, 1.0, 1.0};
    double weightedDistance = 0.0;
    double weights = 0.0;
};

} // namespace rocks::render
