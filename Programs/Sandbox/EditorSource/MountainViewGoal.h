#pragma once

#include <Base/Types.h>

namespace sandbox::mountain {

// 카메라 자리를 고르는 기준이다.
struct MountainViewGoal {
    // 가로 시야(도)다.
    double fieldOfView = 60.0;
    // 이 거리(m) 안의 지형만 layer가 보이는 것으로 친다.
    double layerReach = 1.0e9;
    // layer 하나가 화면에서 이만큼 차지하면 충분하다.
    double layerShare = 0.15;
    // 바라는 하늘의 비율과, 어긋난 만큼 빼는 정도다.
    double skyShare = 0.2;
    double skyPenalty = 5.0;
    // 햇빛이 바로 드는 지형의 비율이 이만큼이면 충분하다. 0이면 햇빛을 보지 않는다.
    double litShare = 0.0;
    // 이 거리(m)보다 가까운 지형은 화면을 가린다.
    double nearLimit = 1.0;
    // 후보마다 쏘는 광선의 수다(가로, 세로).
    rocks::int32 columns = 48;
    rocks::int32 rows = 27;
};

} // namespace sandbox::mountain
