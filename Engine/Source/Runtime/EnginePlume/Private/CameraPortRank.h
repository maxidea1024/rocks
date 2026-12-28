#pragma once

#include <Base/Types.h>
#include <Plume/PlumeParticleId.h>

namespace rocks {

// 가까운 차례 순위 표 원소다(ID 차례로 놓아 질의가 이분 찾기 한다 — Docs/Design/Plume/09-DataPorts/
// 09.18-Pu8g1CameraPort.ko.md 9.18.5절). rank는 거리 정렬 배열의 번호(0이 가장 가까움)다.
struct CameraPortRank {
    PlumeParticleId particle;
    uint32 rank = 0;
};

} // namespace rocks
