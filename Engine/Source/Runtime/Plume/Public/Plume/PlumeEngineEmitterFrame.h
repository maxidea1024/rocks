#pragma once

#include <Base/Types.h>

namespace rocks {

// 이미터 인스턴스 하나의 엔진 값이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.3절, UE FNiagaraEmitterParameters). 이미터 인스턴스가 프레임 시작·실행마다 고쳐 쓰고, 엔진
// 값 공급(PlumeEngineValueBits)이 읽는다.
// - id: 이미터 번호(시스템 slot 차례 — Engine.Emitter.ID).
// - numParticles: 지난 프레임 끝 입자 수(Disabled면 0).
// - totalSpawnedParticles: 재설정 뒤 생성 누계(생성 실행마다 실행 전 값).
// - spawnCountScale: 이미터 생성 수 배율(Engine.Emitter.SpawnCountScale — 11장 규모 전까지 1).
// - randomSeed: 이미터 시드(Emitter.RandomSeed), instanceSeed: Engine.Emitter.InstanceSeed.
// - age: 이미터 나이(Emitter.Age — 이미터 tick에서 나이 += dt 뒤).
// - spawnGroup·executionCount: 그 실행 값(입자 생성 = 그 생성 정보, 입자 갱신 = 0·지난 입자 수).
// - spawnInterval·interpStartDt: 그 생성 실행의 생성 정보 IntervalDt·InterpStartDt
//   (Emitter.SpawnInterval·Emitter.InterpSpawnStartDt — 보간 생성, 08.18.4절. 생성 실행 밖은 0).
// - localSpace·determinism: 이미터 설정 값.
//
// 사용 예:
//   PlumeEngineEmitterFrame emitter;
//   emitter.executionCount = spawnCount;
//   emitter.spawnGroup = info.spawnGroup;
struct PlumeEngineEmitterFrame {
    int32 id = 0;
    int32 numParticles = 0;
    int32 totalSpawnedParticles = 0;
    float spawnCountScale = 1.0f;
    int32 randomSeed = 0;
    int32 instanceSeed = 0;
    float age = 0.0f;
    int32 spawnGroup = 0;
    int32 executionCount = 0;
    float spawnInterval = 0.0f;
    float interpStartDt = 0.0f;
    bool localSpace = false;
    bool determinism = false;
};

} // namespace rocks
