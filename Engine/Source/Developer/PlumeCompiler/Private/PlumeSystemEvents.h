#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlumeCompiler/PlumeCompiledScript.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 이벤트 합치기다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.3절 —
// 생성기 모으기, 처리기 원천·layout 검사, 이미터 실행 순서). 메시지는 result.messages 끝에
// 더한다. 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 보간 생성 link 전 검사다: 생성·갱신 link 입력이 같은 이벤트를 쓰면 DuplicateEventWrite(자리
// 갱신 쪽 WriteEvent 노드, role ParticleUpdate, emitter — UE는 접근 모드마다 쓰기를 한 곳에
// 모아 같은 오류다)다 — Error라 결과가 실패해 link하지 않는다. 오류: OutOfMemory.
Result<void> PlumeCheckLinkEventWrites(NamePool& names, const PlumeCompiledScript& spawn,
                                       const PlumeCompiledScript& update, Guid emitter,
                                       PlumeCompiledSystem& result) noexcept;

// result.emitters[emitterIndex]의 입자 생성·갱신(보간 생성이면 link 결과)이 쓰는 이벤트로
// eventGenerators를 채운다(이름 바이트 차례). 생성·갱신이 같은 이름을 쓰면 한 생성기이고 두
// layout(이름·타입 차례)이 다르면 EventLayoutMismatch(자리 갱신 쪽 노드)다. 두 스크립트가 모두
// 성공했을 때만 부른다. 오류: OutOfMemory.
Result<void> PlumeComposeEventGenerators(NamePool& names, usize emitterIndex,
                                         PlumeCompiledSystem& result) noexcept;

// 활성 이미터마다 eventHandlers(요청 차례)를 채운다: 요청 값, 원천 slot(빈 원천 = 자기, 비활성
// = -1), 원천 생성기 번호. composed는 slot마다 생성기를 모았는지(0·1)다. 원천이 활성이고 생성기를
// 모았는데 sourceEventName 생성기가 없으면 EventNotFound(자리 처리기 출력 노드, role
// ParticleEvent), 처리기 스크립트의 ReadEvent variables가 그 생성기 layout과 다르면
// EventLayoutMismatch(자리 ReadEvent 노드)다. 원천 생성기를 모으지 못했으면(원천 컴파일·link
// 실패) 원천 생성기는 -1이고 검사를 건너뛴다(그 오류를 이미 알렸다). 모든 이미터의
// PlumeComposeEventGenerators 뒤에 부른다. 오류: OutOfMemory.
Result<void> PlumeComposeEventHandlers(const PlumeSystemCompileRequest& request,
                                       Span<const uint8> composed,
                                       PlumeCompiledSystem& result) noexcept;

// result.emitterOrder를 정한다(활성 이미터만): 의존은 emitterDependencies(요청 차례) 다음 처리기
// 원천(처리기 차례 — 빈 값·자기·비활성·없는 이미터는 뺀다). 우선순위는 의존 우선순위 최댓값 +
// 1(DFS — slot 차례로 시작)이고, 지금 경로 위 이미터를 의존으로 만나면 그 의존 하나만 무시하고
// Warning EmitterOrderCycle(subject 그 의존을 가진 이미터 이름 — 시스템당 한 번)이다. 차례는
// 우선순위 오름차순, 같으면 slot 차례다(UE ComputeEmittersExecutionOrder — PUD156).
// 오류: OutOfMemory.
Result<void> PlumeComputeEmitterOrder(const PlumeSystemCompileRequest& request,
                                      PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
