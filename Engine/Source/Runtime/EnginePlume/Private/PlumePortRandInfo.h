#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 함수의 RandomInfo 값이다(엔진 struct PlumeRandInfo — UE FNiagaraRandInfo, Docs/Design/Plume/
// 09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절). Seed3가 −1이면 비결정 난수다.
//
// 사용 예:
//   const PlumePortRandInfo info = PlumePortRandom::ReadInfo(context, 0, row);
//   const Vec3 r = PlumePortDeterministicRand3(info, counter);
struct PlumePortRandInfo {
    int32 seed1 = 0;
    int32 seed2 = 0;
    int32 seed3 = 0;
};

} // namespace rocks
