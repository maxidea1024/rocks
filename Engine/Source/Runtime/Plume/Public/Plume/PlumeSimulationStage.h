#pragma once

#include <Base/Compiler.h>

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeAttributeBinding.h>
#include <Plume/PlumeDirectDispatchElementType.h>
#include <Plume/PlumeGpuDispatchType.h>
#include <Plume/PlumeIterationSource.h>
#include <Plume/PlumeParameterBinding.h>
#include <Plume/PlumeParameterBindingWithValue.h>
#include <Plume/PlumeSimStageExecuteBehavior.h>

namespace rocks {

// 이미터 버전의 시뮬레이션 단계 하나다(UE UNiagaraSimulationStageGeneric — Docs/Design/Plume/
// 08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.2절, PUD500). 단계 스크립트는 이미터
// 그래프에서 ParticleSimulationStage 역할 Plume.Output 노드 가운데 stageId가 id와 같은 것이다.
// GPU 이미터에서만 돈다(CPU 이미터에 켜진 단계가 있으면 컴파일 오류 — PUD501).
//
// 사용 예:
//   PlumeSimulationStage stage(allocator);              // UE 기본값(반복 1, Particles 원천)
//   stage.id = outputNodeStageId;                       // 그래프 출력 노드 stageId와 같게
//   stage.name = names.TryIntern("Pressure").Value();
//   stage.iterationSource = PlumeIterationSource::DirectSet;
//   stage.directDispatchType = PlumeGpuDispatchType::TwoD;
//   (void)PlumeSetBindingInt(stage.elementCountX, 64);
//   (void)PlumeSetBindingInt(stage.elementCountY, 64);
//
// 오류: 컴파일 요청 검사가 빈·겹친 id, 정의 밖 enum, 음수 수, 잘못된 binding·thread 수, 반복 포트
// 없음을 막는다(8.32.4절).
//
// 수명: 이미터 버전 필드로 산다. 문자열·값 byte는 allocator에서 빌린다. name은 자산 Registry 이름
// pool의 이름이다.
ROCKS_STRUCT()
struct ROCKS_PLUME_API PlumeSimulationStage {
    ROCKS_GENERATED_BODY()

    // UE PostInitProperties 기본값으로 만든다. 할당 실패는 Fatal이다(기본 binding 이름·값 —
    // PlumeAttributeBinding 생성자와 같은 규칙).
    explicit PlumeSimulationStage(Allocator& allocator) noexcept;

    // 단계 스크립트 id다(UE Script UsageId). 그래프 ParticleSimulationStage 출력 노드의 stageId와
    // 짝이다.
    ROCKS_PROPERTY() Guid id;
    // 단계 이름이다(UE SimulationStageName — 묶음 반복이 이 이름으로 가리킨다).
    ROCKS_PROPERTY() Name name;
    // 거짓이면 컴파일·실행에서 빠진다(UE bEnabled).
    ROCKS_PROPERTY() bool enabled = true;
    // 실행 중 단계를 켜고 끄는 bool 매개변수다(빈 이름 = 늘 켬 — 입자가 아닌 이름만).
    ROCKS_PROPERTY() PlumeParameterBinding enabledBinding;
    ROCKS_PROPERTY() PlumeIterationSource iterationSource = PlumeIterationSource::Particles;
    // 한 프레임에 잇따라 돌릴 횟수다(기본 int 1 — 입자가 아닌 매개변수만 묶는다).
    ROCKS_PROPERTY() PlumeParameterBindingWithValue numIterations;
    ROCKS_PROPERTY()
    PlumeSimStageExecuteBehavior executeBehavior = PlumeSimStageExecuteBehavior::Always;
    // 참이면 쓴 속성만 같은 버퍼에 쓰는 부분 갱신을 끈다(디버그용 — UE AdvancedDisplay).
    ROCKS_PROPERTY() bool disablePartialParticleUpdate = false;
    // DataPort 원천의 반복 포트 매개변수 이름이다(예: "User.Grid" — 다른 원천에서는 무시).
    ROCKS_PROPERTY() String dataPort;
    // 참이면 particleIterationStateBinding 값이 범위 안인 입자만 돈다(Particles 원천만).
    ROCKS_PROPERTY() bool particleIterationStateEnabled = false;
    // 상태 int 입자 속성이다(기본 StateIndex, source ExplicitParticles).
    ROCKS_PROPERTY() PlumeAttributeBinding particleIterationStateBinding;
    // 상태 값의 닫힌 범위다(x 아래, y 위).
    ROCKS_PROPERTY() IntVec2 particleIterationStateRange = IntVec2(0, 0);
    // 참이면 반복 포트가 여러 차원을 말해도 1차원으로 띄운다.
    ROCKS_PROPERTY() bool gpuDispatchForceLinear = false;
    // 참이면 thread 묶음 크기를 아래 셋으로 정한다(Particles 원천에서는 무시).
    ROCKS_PROPERTY() bool overrideGpuDispatchNumThreads = false;
    // thread 묶음 크기다(static int — 기본 64·1·1, 셰이더 [numthreads]라 컴파일 때 정한다).
    ROCKS_PROPERTY() PlumeParameterBindingWithValue overrideGpuDispatchNumThreadsX;
    ROCKS_PROPERTY() PlumeParameterBindingWithValue overrideGpuDispatchNumThreadsY;
    ROCKS_PROPERTY() PlumeParameterBindingWithValue overrideGpuDispatchNumThreadsZ;
    // DirectSet 원천의 dispatch 차원이다(Custom은 편집기 목록에 없다).
    ROCKS_PROPERTY() PlumeGpuDispatchType directDispatchType = PlumeGpuDispatchType::OneD;
    ROCKS_PROPERTY()
    PlumeDirectDispatchElementType directDispatchElementType =
        PlumeDirectDispatchElementType::NumThreads;
    // DirectSet 원천의 차원별 원소 수다(기본 int 0 — 입자가 아닌 매개변수만 묶는다).
    ROCKS_PROPERTY() PlumeParameterBindingWithValue elementCountX;
    ROCKS_PROPERTY() PlumeParameterBindingWithValue elementCountY;
    ROCKS_PROPERTY() PlumeParameterBindingWithValue elementCountZ;
};

} // namespace rocks
