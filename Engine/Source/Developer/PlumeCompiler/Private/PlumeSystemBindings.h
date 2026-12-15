#pragma once

#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompiledSystem.h>
#include <PlumeCompiler/PlumeSystemCompileRequest.h>

// 시스템 합성의 결합 단계다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e2 uniform 근원 결합·즉시 상수 값·이미터 제어 결합). 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 모든 스크립트(시스템 생성·갱신, 활성 이미터 slot 순서로 입자 생성·갱신)의 uniformSources,
// result.liveConstants, systemExecutionState와 이미터 executionState·spawnInfos를 정하고 메시지
// (TypeMismatch·ParameterNotProvided·LiveConstantTypeMismatch·InvalidPinValue·
// SystemStateNotWritten·EmitterStateNotWritten)를 result.messages 끝에 더한다. 모든 단계가 성공한
// 뒤에만 부른다. 오류는 할당 실패뿐이다.
Result<void> BindPlumeSystem(const PlumeSystemCompileRequest& request,
                             PlumeCompiledSystem& result) noexcept;

} // namespace rocks::plume_compiler_detail
