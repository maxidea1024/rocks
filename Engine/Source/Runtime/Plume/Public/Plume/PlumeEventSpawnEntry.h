#pragma once

#include <Base/Types.h>

// 이미터 한 tick의 SpawnedParticles 처리기 생성 목록 원소다(Docs/Design/Plume/08-Simulation/
// 08.21-Pu5gEvents.ko.md 8.21.5절 2·5·6단계). 이미터 인스턴스 안에서만 쓴다.
// - handler: 처리기 차례(PlumeCompiledEmitterData::eventHandlers 번호)다.
// - row: 원천 이벤트 행이다(6단계 처리기가 noadvance로 읽는다 — 수 0인 행을 빼도 제 행을 읽는다).
// - count: 생성 수다. 5단계 뒤에는 실제로 만든 입자 수다(남은 자리·생성 스크립트 kill 반영).
// - start: 5단계가 만든 입자의 첫 행(그 tick 입자 버퍼)이다.
//
// 수명: 값 타입이다.
namespace rocks {

struct PlumeEventSpawnEntry {
    int32 handler = 0;
    int32 row = 0;
    int32 count = 0;
    int32 start = 0;
};

} // namespace rocks
