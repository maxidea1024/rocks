#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCompiledSimStageLoop.h>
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

// 묶음 반복 구간 만들기의 실패 이유다(8.32.5절). reason이 비면 성공이다. reason은 영어 detail 글
// ("not found"·"ambiguous"·"end before start"·"overlap"·"loop count"·"binding" — 정적 글),
// subject는 잘못된 묶음의 시작 단계 이름이다.
struct PlumeSimStageLoopFailure {
    StringView reason;
    Name subject;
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
// - Gpu 이미터: 묶음 반복(PlumeBuildSimStageLoops — 잘못이면 InvalidSimStageLoop, subject 시작
//   이름, detail 이유).
// subject의 단계 이름은 비면 id 글이다. 메시지는 role SystemSpawn, emitter는 그 이미터 id다.
// Error가 있으면 valid가 거짓이 된다. 오류: OutOfMemory, InvalidArgument(이름이 요청 pool 밖).
Result<void> PlumeCheckSimStages(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                 PlumeCompiledSystem& result, bool& valid) noexcept;

// request.emitters[emitterIndex]의 묶음 반복을 실행 구간으로 바꾼다(8.32.5절 — UE
// FNiagaraSimStageExecutionData::Build). 메시지는 내지 않는다(요청 검사와 단계 합성 (가)가 함께
// 쓴다). 꺼졌거나 이름이 빈 묶음은 건너뛰고, 이름은 켜진 사용자 단계에서 찾는다. 수 binding은 int
// 매개변수로 풀어("Emitter." → 이미터 고유 이름) 싣는다. 못 찾음·모호한 이름·끝 < 시작·수 범위
// 밖·겹침·"Particles." binding이면 첫 잘못을 failure에 두고 out을 비운 채 성공한다. 잘못이 없으면
// out은 단계 0부터 끝 단계까지 빈틈없이 이은 구간이다(1개 이상, 첫 구간은 수 1·빈 binding).
// 오류: OutOfMemory, InvalidArgument(이름이 요청 pool 밖).
Result<void> PlumeBuildSimStageLoops(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                     Array<PlumeCompiledSimStageLoop>& out,
                                     PlumeSimStageLoopFailure& failure) noexcept;

} // namespace rocks::detail
