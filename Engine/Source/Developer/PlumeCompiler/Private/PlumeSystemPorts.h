#pragma once

#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 포트 처리다(Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.8절 —
// owner 다시 쓰기·User 포트 대조·형식 구역 PortBindings 글 사본). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

// 보간 생성 link 뒤에 부른다. 모든 활성 스크립트(시스템 생성·갱신, 활성 이미터의 입자 생성·갱신·
// 처리기)의 Node 원소 owner를 바꾼다: Request는 시스템 스크립트면 System(emitter -1), 이미터
// 스크립트면 Emitter(그 slot 번호), StageEmitter는 Emitter(요청 emitters 번호 = slot 번호)다.
// Script·Parameter는 그대로다. 그다음 User. Parameter 원소를 request.userParameters와 대조한다
// (숫자 User 결합과 같은 Name 비교): 같은 이름이 없으면 PortParameterUnbound(Error), 타입이 다르면
// TypeMismatch(subject 이름)다. 메시지 자리는 그 이름 원소를 가진 첫 스크립트(role·이미터)이고
// 이름마다 한 번이다(PUD258). 오류: OutOfMemory·이름 pool 조회 실패.
Result<void> PlumeComposePorts(const PlumeSystemCompileRequest& request, NamePool& names,
                               PlumeCompiledSystem& result) noexcept;

// 모든 단계가 성공한 뒤에 부른다. result.portBindings를 형식 스크립트 차례(시스템 생성·갱신,
// 활성 이미터 slot 차례로 입자 생성·갱신·처리기)로 채운다(이름은 글 사본 — 형식 쓰기가 pool 없이
// 쓴다). 모든 스크립트가 원소 0이면 비운다(구역 없음). 오류: OutOfMemory·이름 pool 조회 실패.
Result<void> PlumeCopyPortBindings(const PlumeSystemCompileRequest& request, NamePool& names,
                                   PlumeCompiledSystem& result) noexcept;

} // namespace rocks::detail
