#pragma once

#include <Base/Types.h>

// HLSL 백엔드가 낸 kernel의 서술이다(Docs/Design/Plume/08-Simulation/08.26-Pu9aHlslBackend.ko.md
// 8.26.1절). 실행 준비(PU9c)가 버퍼 크기·바인딩을 정할 때 쓴다.
//
// 사용 예:
//   const uint32 words = info.floatComponents * stride;
namespace rocks {

struct PlumeGpuKernelInfo {
    // 데이터셋 0의 성분 수(갱신 IR 출력 layout).
    uint16 floatComponents = 0;
    uint16 intComponents = 0;
    uint16 halfComponents = 0;
    // 두 IR의 uniform slot 수.
    uint32 spawnUniformSlots = 0;
    uint32 updateUniformSlots = 0;
    // 영속 ID(AcquireId·UpdateId)를 쓴다 — ID 표·free ID 버퍼가 필요하다.
    bool usesIds = false;
    // 남김 mask가 상수 참이 아닌 IR이 있다(원자 압축).
    bool usesCompaction = false;
    bool usesNoise = false;
    bool usesRandom = false;
    // 포트 구역 word 수(요청 그대로 — 08.28.2절 6항).
    uint32 portWords = 0;
};

} // namespace rocks
