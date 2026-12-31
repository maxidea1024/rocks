#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 시뮬레이션 단계 요청 검사다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4·8.32.5절 — 합성 앞, 활성 이미터만). 모듈 밖에 보이지
// 않는다.
namespace rocks::detail {

// 단계 0(생성·갱신)의 이름이다(UE UNiagaraSimulationStageBase::ParticleSpawnUpdateName). 사용자
// 단계가 쓰지 못한다(PUD511).
inline constexpr StringView PlumeSimStageSpawnUpdateName = "ParticleSpawnUpdate";

// 반복·묶음 수 상한이다(셰이더에 16 bit로 묶음 — PUD512).
inline constexpr int32 PlumeSimStageMaxCount = 32767;

// 켜진 단계 수 상한이다(UE SimulationStageBodyMax).
inline constexpr usize PlumeSimStageMaxStages = 100;

// 묶음 반복 실행 구간 하나다(UE FNiagaraSimStageExecutionLoopData — 8.32.5절). start·end는 단계
// 번호(0 = 생성·갱신, 켜진 사용자 단계가 1부터)이고 닫힌 범위다.
struct PlumeSimStageLoopRange {
    int32 numLoops = 1;
    Name numLoopsBinding;
    uint32 start = 0;
    uint32 end = 0;
};

// request.emitters[emitterIndex](활성)의 시뮬레이션 단계를 본다(8.32.4절):
// - Cpu 이미터: 켜진 단계마다 SimulationStagesNotSupportedOnCpu(나머지 검사는 하지 않는다 —
//   PUD501).
// - 켜진 단계: null 단계·빈 id·앞 단계나 처리기와 겹친 id → InvalidNodeProperties(subject id 글 —
//   나머지 검사를 건너뛴다), 출력 노드 짝 → OutputNodeMissing·InvalidNodeProperties, 정의 밖 enum·
//   DirectSet의 Custom·단계 0 이름 → InvalidNodeProperties, DataPort 빈 이름 →
//   IterationPortMissing, DataPort 이름 → IterationPortUnsupported(반복 포트는 PU10c), binding
//   타입·값·범위 → InvalidNodeProperties, 상태 반복 + Particles 아닌 원천·Particles 아닌 binding →
//   InvalidNodeProperties.
// - 켜진 단계가 100을 넘으면 TooManySimulationStages(subject 이미터 이름).
// - Gpu 이미터: 묶음 반복(PlumeBuildSimStageLoops). 검사를 지난 단계의 UnsupportedFeature는 단계
//   결과 정보(PlumeComposeSimStages)가 낸다(PU10a2c까지).
// subject의 단계 이름은 비면 id 글이다. 메시지는 role SystemSpawn, emitter는 그 이미터 id다.
// Error가 있으면 valid가 거짓이 된다. 오류: OutOfMemory, InvalidArgument(이름이 요청 pool 밖).
Result<void> PlumeCheckSimStages(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                 PlumeCompiledSystem& result, bool& valid) noexcept;

// request.emitters[emitterIndex]의 묶음 반복을 실행 구간으로 바꾼다(8.32.5절 — UE
// FNiagaraSimStageExecutionData::Build). 꺼졌거나 이름이 빈 묶음은 건너뛰고, 이름은 켜진 사용자
// 단계에서 찾는다. 못 찾음·끝 < 시작·겹침·모호한 이름·수 범위 밖이면 InvalidSimStageLoop(subject
// 시작 이름, detail 이유)를 더하고 valid를 거짓으로 둔다(out은 비운다). 성공하면 out은 단계 0부터
// 끝 단계까지 빈틈없이 이은 구간이다(1개 이상). 오류: OutOfMemory, InvalidArgument(이름이 요청
// pool 밖).
Result<void> PlumeBuildSimStageLoops(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                     Array<PlumeSimStageLoopRange>& out,
                                     PlumeCompiledSystem& result, bool& valid) noexcept;

} // namespace rocks::detail
