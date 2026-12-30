#pragma once

#include <Base/Types.h>

// 모듈레이션 에셋·스냅숏의 상한과 기본값이다(Docs/Design/AudioSystem 3.53.2절). 스냅숏이 상한을
// 넘으면 MakeRef가 CapacityExceeded다.
namespace rocks {

// 버스 하나의 생성기 수다.
inline constexpr uint32 MaxControlBusGenerators = 8;
// patch 하나의 입력 수다.
inline constexpr uint32 MaxControlPatchInputs = 16;
// 믹스 하나의 단계 수다.
inline constexpr uint32 MaxControlMixStages = 32;
// 대상 하나의 모듈레이터 수다(재생 routing 합집합도 이 수를 넘지 않는다).
inline constexpr uint32 MaxDestinationModulators = 8;
// 진단용으로 복사하는 이름의 앞 byte 수다.
inline constexpr uint32 MaxControlNameBytes = 64;
// 버스 address의 byte 수다.
inline constexpr uint32 MaxControlAddressBytes = 64;
// 믹스 단계의 attack·release 기본값(초 — UE FSoundModulationMixValue)이다.
inline constexpr float DefaultControlMixFadeSeconds = 0.1f;

} // namespace rocks
