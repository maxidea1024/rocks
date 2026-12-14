#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스크립트가 쓰이는 자리다(Docs/Design/Plume/04-AssetModel.ko.md 4.11.2절, UE ENiagaraScriptUsage와
// 같은 순서). ParticleSpawnInterpolated·ParticleGpuCompute는 컴파일러 내부 전용이라 편집기 목록에
// 나오지 않는다.
ROCKS_ENUM()
enum class PlumeScriptRole : uint8 {
    // 모듈이 부르는 함수다.
    Function = 0,
    // 입자·이미터·시스템 단계 스택에 쌓는 모듈이다.
    Module = 1,
    // 모듈 입력에 꽂는 값 계산이다.
    DynamicInput = 2,
    // 입자 생성 단계다.
    ParticleSpawn = 3,
    // 프레임 안 보간 생성(갱신 스크립트를 합친 생성 — 내부 전용)이다.
    ParticleSpawnInterpolated = 4,
    // 입자 갱신 단계다.
    ParticleUpdate = 5,
    // 이벤트 처리 단계다.
    ParticleEvent = 6,
    // 시뮬레이션 단계다.
    ParticleSimulationStage = 7,
    // GPU 합본 셰이더(내부 전용)다.
    ParticleGpuCompute = 8,
    // 이미터 생성 단계다.
    EmitterSpawn = 9,
    // 이미터 갱신 단계다.
    EmitterUpdate = 10,
    // 시스템 생성 단계다.
    SystemSpawn = 11,
    // 시스템 갱신 단계다.
    SystemUpdate = 12,
};

} // namespace rocks
