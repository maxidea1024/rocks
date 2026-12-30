#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Plume/PlumeScriptVariable.h>
#include <PlumeCompiler/PlumeCompileVariable.h>

// 자산 스크립트 변수(PlumeScriptVersion::variables)를 컴파일 변수로 푼다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.16-AddVelocity.ko.md PU4f2c1). 해석기(PlumeScriptResolver)가
// 버전 그래프와 함께 돌려줄 목록을 만들 때 쓴다. 타입 이름은 타입 등록표(PlumeTypeRegistry)에서
// 찾는다. 이름·binding Name은 그대로 옮긴다 — 자산의 Name은 names pool(요청 등록표 pool)의
// 이름이어야 한다.
//
// 사용 예:
//   Array<PlumeCompileVariable> variables(allocator);
//   if (auto built = BuildPlumeCompileVariables(names, version.variables, variables); !built) {
//       return built;
//   }
//
// 오류: 모르는 타입 이름 NotFound(Error 로그와 함께), 이름 pool 오류, 할당 실패. 실패하면 out은
// 쓰지 않는다. 성공하면 out은 source와 같은 순서의 새 목록이다(앞 내용은 지운다).
namespace rocks {

ROCKS_PLUMECOMPILER_API Result<void>
BuildPlumeCompileVariables(NamePool& names, Span<const PlumeScriptVariable> source,
                           Array<PlumeCompileVariable>& out) noexcept;

} // namespace rocks
