#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 포트가 요구하는 tick 그룹 범위다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.2·9.10.8절, UE CalculateTickGroup·CalculateFinalTickGroup). first 이상 last 이하의 phase에서
// 돌아야 한다. 번호는 묶음 tickGroup과 같은 phase 번호이고 Plume 모듈은 해석하지 않는다(교집합만
// 만든다). 뜻은 EnginePlume이 정한다(PlumeWorldSubsystem.h — PrePhysics 0 … PreRender 3).
// 기본값은 제한 없음이다.
//
// 사용 예(PrePhysics 뒤에 돌아야 하는 포트):
//   PlumePortTickGroups groups;
//   groups.first = 1;
//
// 수명: 값 타입이다.
struct PlumePortTickGroups {
    uint32 first = 0;
    uint32 last = NumericLimits<uint32>::Max();
};

} // namespace rocks
