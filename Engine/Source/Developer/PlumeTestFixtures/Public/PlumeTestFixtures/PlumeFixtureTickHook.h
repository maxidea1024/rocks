#pragma once

#include <Plume/PlumePortInstanceContext.h>

// PlumeFixtureTickPort의 앞 tick hook이다(Docs/Design/Plume/09-DataPorts/
// 09.17-Pu8gEngineObjectPorts.ko.md 9.17.4절 warmup 시험). 시험이 hook을 걸면 실행 객체의
// TickInstance(시뮬레이션 앞)가 셈을 올린 뒤 그 문맥으로 부른다. warmup tick(AddInstance 안)에서
// 포트가 인스턴스 소유자를 찾는지 보는 시험이 쓴다.
//
// 사용 예:
//   SetPlumeFixtureTickHook([](const PlumePortInstanceContext& context) noexcept { ... });
//   ... 시험 ...
//   SetPlumeFixtureTickHook(nullptr);
//
// 스레드: 시험 스레드에서 걸고 푼다(묶음 tick과 겹치지 않을 때). hook은 묶음 소유 스레드에서
// 불린다. 수명: 시험이 끝나기 전에 null로 푼다.
namespace rocks {

using PlumeFixtureTickHook = void (*)(const PlumePortInstanceContext& context) noexcept;

ROCKS_PLUMETESTFIXTURES_API void SetPlumeFixtureTickHook(PlumeFixtureTickHook hook) noexcept;

} // namespace rocks
