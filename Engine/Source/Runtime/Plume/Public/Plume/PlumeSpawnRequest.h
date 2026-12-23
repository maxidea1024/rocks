#pragma once

#include <Base/Types.h>

namespace rocks {

// 이미터 하나의 생성 요청이다(UE FNiagaraSpawnInfo — Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.6절). 시스템 스크립트가 쓴 생성 정보 열(PlumeSpawnInfo
// struct)을 결과 옮기기가 인스턴스 행마다 이미터로 옮긴다.
// - count: 이번 프레임 생성 수(양수만 생성 합계에 든다).
// - interpStartDt·intervalDt: 보간 생성 시작 시각·간격(PU5d가 쓴다).
// - spawnGroup: 생성 실행의 Emitter.SpawnGroup 값.
//
// 사용 예:
//   for (const PlumeSpawnRequest& request : instance->Emitter(0).SpawnRequests()) {
//       if (request.count > 0) { total += request.count; }
//   }
struct PlumeSpawnRequest {
    int32 count = 0;
    float interpStartDt = 0.0f;
    float intervalDt = 0.0f;
    int32 spawnGroup = 0;
};

} // namespace rocks
