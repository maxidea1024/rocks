#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Plume/ParticleAllocationMode.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeBoundsCalculator.h>
#include <Plume/PlumeBoundsMode.h>
#include <Plume/PlumeInterpolatedSpawnMode.h>
#include <Plume/PlumeSimTarget.h>

namespace rocks {

class ParticleAllocationEstimate;

// 이미터 하나의 실행 설정이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md
// 8.16.2절, PUD133). 자산 PlumeEmitterVersion의 같은 이름 필드에서 온다(변환은 PU5h).
// - simTarget: Cpu만 돈다(GPU 실행은 PU9c). Gpu면 그 이미터는 Disabled이고 경고 로그를 낸다
//   (PUD136). 컴파일 결과의 GPU kernel 유무(hasGpuKernel)와 맞아야 한다 — 다르면 Disabled + 어긋남
//   경고다(08.27.4절).
// - interpolatedSpawn: 컴파일 결과 입자 생성 역할(ParticleSpawnInterpolated인가)과 맞아야 한다.
//   다르면 Disabled + 경고다(08.18.4절 — PUD136의 보간 부분은 PU5d2에서 지웠다).
// - localSpace·determinism: 엔진 값 Emitter.LocalSpace·Emitter.Determinism의 공급 값이다(단계
//   틀에서는 컴파일러가 접는다 — 8.16.3절).
// - randomSeed: 이미터 시드 = randomSeed + 인스턴스 시드 offset(8.16.4절).
// - allocation·preAllocationCount: ComputeParticleAllocation 입력(5.8.3절).
// - estimate: AutomaticEstimate의 할당 추정(이미터 자산 데이터에 하나). 없으면 추정 0이다.
// - boundsMode·fixedBounds: 이미터 경계 방식과 Fixed 모드 경계(무효면 ±100 — UE 기본, 유효면
//   IsWellFormed여야 한다 — 아니면 묶음 만들기 InvalidArgument. 8.19.4절).
// - boundsCalculators: Dynamic 모드의 렌더러별 경계 계산 서술(비면 Dynamic 결과 무효).
//
// 사용 예:
//   PlumeEmitterSimSettings emitter;
//   emitter.allocation = ParticleAllocationMode::FixedCount;
//   emitter.preAllocationCount = 256;
//
// 수명: estimate는 이 설정으로 만든 묶음보다 오래 살아야 한다. boundsCalculators는 묶음을 만드는
// 동안만 유효하면 된다(묶음이 열 번호로 풀어 둔다).
struct PlumeEmitterSimSettings {
    PlumeSimTarget simTarget = PlumeSimTarget::Cpu;
    bool localSpace = false;
    bool determinism = false;
    int32 randomSeed = 0;
    PlumeInterpolatedSpawnMode interpolatedSpawn = PlumeInterpolatedSpawnMode::NoInterpolation;
    ParticleAllocationMode allocation = ParticleAllocationMode::AutomaticEstimate;
    int32 preAllocationCount = 0;
    ParticleAllocationEstimate* estimate = nullptr;
    PlumeBoundsMode boundsMode = PlumeBoundsMode::Dynamic;
    PlumeBounds fixedBounds;
    Span<const PlumeBoundsCalculator> boundsCalculators;
};

} // namespace rocks
