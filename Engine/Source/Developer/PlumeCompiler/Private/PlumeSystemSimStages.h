#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 시뮬레이션 단계 결과 정보다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4절 7·8항, 8.32.6·8.32.7·8.32.8절, PUD514). 두 차례로
// 나뉜다: (가) PlumeComposeSimStages는 단계 스크립트 컴파일 뒤·결합 앞(kernel이 쓰기 정보를 쓴다),
// (나) PlumeResolveSimStageThreads는 static 변수 합치기 뒤(thread 수 binding이 그 기록을 읽는다).
// 메시지는 role ParticleSimulationStage, emitter는 그 이미터 id다. 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// (가) 켜진 GPU 이미터의 단계 스크립트가 모두 성공했으면 slot.simStageInfos를 켜진 단계 차례로
// 채운다:
// - 원천·실행·dispatch 차원·원소 뜻(8.32.8절): Particles는 OneD, DirectSet은 directDispatchType·
//   directDispatchElementType. thread 수는 차원 기본값(OneD 64·1·1, TwoD 8·8·1, ThreeD 4·4·4 —
//   Particles는 늘 OneD 64·1·1)이고 DirectSet override 값은 (나)가 정한다.
// - 쓰기 정보: writesAlive는 스크립트 writesAlive, writesParticles는 쓴 속성이 있거나 writesAlive,
//   partialParticleUpdate는 !disablePartialParticleUpdate && writesParticles && !writesAlive &&
//   readsOwnParticles[slot] == 0(PUD506), setAttributes는 부분 쓰기일 때 쓴 속성의 layout 변수
//   번호 오름차순(layout에 없으면 컴파일러 결함 — InternalError, subject 속성 이름).
// - 상태 반복: 속성을 PlumeResolveBinding(Particles)으로 풀어 layout의 int 하나 변수를
//   찾는다(없거나 맞지 않으면 ParticleStateAttributeMissing, subject 속성 이름).
//   writesParticles이고 부분 쓰기가 아니면 ParticleStateIterationInvalid(subject 단계 이름).
// - 실행 조건·반복 수·원소 수 binding(8.32.9.2절): 풀린 이름과 기본값, 원소 수는 DirectSet 차원이
//   쓰는 칸만.
// 또 켜진 GPU 이미터의 단계 스크립트가 모두 성공했으면(단계 0개 포함) slot.simStageLoops에 묶음
// 구간을 채운다(PlumeBuildSimStageLoops — 잘못이 나오면 컴파일러 결함이라 InternalError, subject
// 이미터 이름). readsOwnParticles는 이미터 slot마다 그 이미터 입자를 포트가 읽는지(요청
// attributesReadByPorts 또는 자기 속성 포트 읽기)다. 오류: OutOfMemory, InvalidArgument(이름이 요청
// pool 밖).
Result<void> PlumeComposeSimStages(const PlumeSystemCompileRequest& request,
                                   Span<const uint8> readsOwnParticles,
                                   PlumeCompiledSystem& result) noexcept;

// (나) DirectSet + override 단계의 thread 수를 정한다: binding 이름이 비면 기본값, 아니면 이미터
// 고유 이름으로 푼 이름을 result.staticVariables에서 대소문자 무시로 찾는다(없으면
// StageStaticBindingNotFound — subject 푼 이름, int가 아니면 InvalidNodeProperties). thread 수는
// 모두 1 이상, X·Y ≤ 1024, Z ≤ 64, 곱 ≤ 1024, OneD는 Y·Z 1, TwoD는 Z 1이어야 하고 아니면
// InvalidNodeProperties(subject 단계 이름). 오류: OutOfMemory, InvalidArgument(이름이 요청 pool
// 밖).
Result<void> PlumeResolveSimStageThreads(const PlumeSystemCompileRequest& request,
                                         PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
