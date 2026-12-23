#pragma once

#include <Base/Types.h>
#include <Plume/ParticleAllocationMode.h>
#include <Plume/PlumeLimits.h>

namespace rocks {

// ComputeParticleAllocation의 결과다.
struct ParticleAllocation {
    int32 allocation = 0; // 버퍼에 잡을 인스턴스 수
    int32 dropped = 0;    // 담지 못해 버리는 인스턴스 수(FixedCount 상한·전역 상한)
    // 자르기 전 할당(모드별 계산 — 추정·preAllocation 포함)이 전역 상한
    // (PlumeMaxCpuParticlesPerEmitter)을 넘었다(UE AllocationSize >
    // GMaxNiagaraCPUParticlesPerEmitter). 호출자(PU5 이미터 인스턴스)는 UE처럼 그 프레임 생성을
    // 모두 버리고 할당 추정을 지우며 경고를 한 번 남긴다(5.8.3절). FixedCount는
    // preAllocationCount가 1,000,000을 넘을 때만이다.
    bool overLimit = false;
};

// 이번 프레임 버퍼 크기를 정한다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.8.3절 표, UE
// FNiagaraEmitterInstance의 AllocationSize). required = 살아 있는 수 + 생성 수다. 음수 입력은 0으로
// 본다.
// - AutomaticEstimate: max(estimate, required).
// - ManualEstimate: max(preAllocationCount, required).
// - FixedCount: preAllocationCount(UE는 추정 = preAllocationCount, 상한 = preAllocationCount라
//   늘 그 크기를 잡는다). 넘는 수가 dropped다.
// 모두 PlumeMaxCpuParticlesPerEmitter로 자르고, 담지 못하는 수를 dropped에 둔다. 자르기 전 값이
// 상한을 넘으면 overLimit이다(필요 수가 작아도 추정·preAllocation이 넘으면 그렇다).
//
// 사용 예:
//   auto plan = ComputeParticleAllocation(ParticleAllocationMode::FixedCount, 100, 0, 130);
//   // plan.allocation == 100, plan.dropped == 30
ROCKS_PLUME_API ParticleAllocation ComputeParticleAllocation(ParticleAllocationMode mode,
                                                             int32 preAllocationCount,
                                                             int32 estimate,
                                                             int32 required) noexcept;

} // namespace rocks
