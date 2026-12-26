#pragma once

#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 포트 처리다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.8절 —
// owner 다시 쓰기·형식 구역 PortBindings 글 사본, 09.9-Pu8cPortCook.ko.md 9.9.2절 — 근원 풀이).
// 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 보간 생성 link 뒤에 부른다. 모든 활성 스크립트(시스템 생성·갱신, 활성 이미터의 입자 생성·갱신·
// 처리기)의 Node 원소 owner를 바꾼다: Request는 시스템 스크립트면 System(emitter -1), 이미터
// 스크립트면 Emitter(그 slot 번호), StageEmitter는 Emitter(요청 emitters 번호 = slot 번호)다.
// Script·Parameter는 그대로다. 그다음 앞 단계에 Error가 없으면 근원 풀이(9.9.2절)를 한다: User
// 선언과 시스템 스크립트 mapWrites로 할당·묶음을 모으고(겹침 PortParameterAssignedTwice, 고리
// PortParameterBindingCycle), Parameter 원소를 묶음 끝 이름의 할당으로 푼다(없으면 User. 이름은
// PortParameterUnbound, 그 밖은 PortParameterUnwritten, 타입이 다르면 TypeMismatch — 모두 Error,
// 이름·code마다 한 번). 원소마다 source(처음 쓰인 차례)를 정하고 result.portSources를 채운다.
// Error가 있으면 portSources는 비어 있다. 오류: OutOfMemory·이름 pool 조회 실패.
Result<void> PlumeComposePorts(const PlumeSystemCompileRequest& request, NamePool& names,
                               PlumeCompiledSystem& result) noexcept;

// 모든 단계가 성공한 뒤에 부른다. result.portBindings를 형식 스크립트 차례(시스템 생성·갱신,
// 활성 이미터 slot 차례로 입자 생성·갱신·처리기)로 채운다(이름은 글 사본 — 형식 쓰기가 pool 없이
// 쓴다). 모든 스크립트가 원소 0이면 비운다(구역 없음). 오류: OutOfMemory·이름 pool 조회 실패.
Result<void> PlumeCopyPortBindings(const PlumeSystemCompileRequest& request, NamePool& names,
                                   PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
