#pragma once

#include <Base/Types.h>
#include <Plume/PlumeParticleId.h>

namespace rocks {

// 카메라에서 잰 입자 하나의 거리다(UE FDistanceData — Docs/Design/Plume/09-DataPorts/
// 09.18-Pu8g1CameraPort.ko.md 9.18.3절). order는 그 프레임에 넣은 차례다(tick이 정렬 직전에 매긴다
// — 같은 거리의 차례를 지키는 안정 정렬 열쇠).
struct CameraPortDistance {
    PlumeParticleId particle;
    double distanceSquared = 0.0;
    uint32 order = 0;
};

} // namespace rocks
