#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 시뮬레이션 단계 결과 정보다(Docs/Design/Plume/08-Simulation/
// 08.32-Pu10aSimulationStages.ko.md 8.32.4절 7·8항, 8.32.6·8.32.8절 — 단계 스크립트 컴파일과 static
// 변수 합치기 뒤). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 켜진 GPU 이미터의 단계 스크립트가 모두 성공했으면 slot.simStageInfos를 켜진 단계 차례로 채운다:
// - dispatch 값(8.32.8절): Particles는 OneD 64·1·1(override 무시), DirectSet은 directDispatchType·
//   directDispatchElementType과 override면 thread 수 binding(이름이 비면 기본값, 아니면 이미터
//   고유 이름으로 푼 이름을 result.staticVariables에서 대소문자 무시로 찾음 — 없으면
//   StageStaticBindingNotFound, int가 아니면 InvalidNodeProperties), 아니면 차원 기본값.
//   thread 수는 모두 1 이상, X·Y ≤ 1024, Z ≤ 64, 곱 ≤ 1024, OneD는 Y·Z 1, TwoD는 Z 1이어야 하고
//   아니면 InvalidNodeProperties(subject 단계 이름).
// - 쓰기 정보: writesAlive는 스크립트 writesAlive, writesParticles는 쓴 속성이 있거나 writesAlive,
//   partialParticleUpdate는 !disablePartialParticleUpdate && writesParticles && !writesAlive &&
//   readsOwnParticles[slot] == 0(PUD506), setAttributes는 부분 쓰기일 때 쓴 속성의 layout 변수
//   번호 오름차순.
// - 상태 반복: 속성을 PlumeResolveBinding(Particles)으로 풀어 layout의 int 변수를 찾는다(없거나
//   int가 아니면 ParticleStateAttributeMissing, subject 속성 이름). writesParticles이고 부분 쓰기가
//   아니면 ParticleStateIterationInvalid(subject 단계 이름).
// 검사를 지난 단계마다 UnsupportedFeature(subject 단계 이름)를 낸다(kernel·형식에 단계가 들어가는
// PU10a2c까지 — 단계가 말없이 빠지지 않게). 메시지는 role ParticleSimulationStage, emitter는 그
// 이미터 id다. readsOwnParticles는 이미터 slot마다 그 이미터 입자를 포트가 읽는지(요청
// attributesReadByPorts 또는 자기 속성 포트 읽기)다. 오류: OutOfMemory, InvalidArgument(이름이 요청
// pool 밖).
Result<void> PlumeComposeSimStages(const PlumeSystemCompileRequest& request,
                                   Span<const uint8> readsOwnParticles,
                                   PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
