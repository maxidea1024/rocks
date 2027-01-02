#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 결합 단계다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2 uniform 근원 결합·즉시 상수 값·이미터 제어 결합). 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 모든 스크립트(시스템 생성·갱신, 활성 이미터 slot 순서로 입자 생성·갱신·처리기)의 uniformSources,
// result.liveConstants, systemExecutionState와 이미터 executionState·spawnInfos를 정하고 메시지
// (TypeMismatch·ParameterNotProvided·LiveConstantTypeMismatch·InvalidPinValue·
// SystemStateNotWritten·EmitterStateNotWritten)를 result.messages 끝에 더한다. 모든 단계가 성공한
// 뒤에만 부른다. 오류는 할당 실패뿐이다.
ROCKS_PLUMECOMPILER_API Result<void> BindPlumeSystem(const PlumeSystemCompileRequest& request,
                                                     PlumeCompiledSystem& result) noexcept;

// 즉시 상수 값 메시지(LiveConstantTypeMismatch·길이 InvalidPinValue)를 result.liveConstants 차례로
// result.messages 끝으로 옮긴다(나머지 차례는 그대로). 캐시 컴파일은 값 메시지를
// ApplyPlumeLiveConstantValues가 끝에 붙이므로, 새 컴파일과 캐시 컴파일의 메시지 차례가 같아진다
// (06.12.11절). CompilePlumeSystem의 마지막 단계다.
void MovePlumeLiveValueMessagesLast(const PlumeSystemCompileRequest& request,
                                    PlumeCompiledSystem& result) noexcept;

// 보간 생성 link 입력(Update 문맥 갱신 — 08.18.3절 4)의 uniform 근원을 정한다. emitter는 slot
// 번호다. link 자리는 Unbound이고, 결합 메시지는 버린다(같은 그래프의 None 갱신이 이미 냈다 —
// 즉시 상수는 result.liveConstants에 같은 규칙으로 더한다). BindPlumeSystem 뒤에 부른다. 오류는
// 할당 실패뿐이다.
Result<void> BindPlumeLinkInput(const PlumeSystemCompileRequest& request,
                                PlumeCompiledScript& script, int32 emitter, Guid emitterId,
                                PlumeCompiledSystem& result) noexcept;

} // namespace rocks::plume_compiler_detail
