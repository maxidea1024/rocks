#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeCodeForm.h>
#include <PlumeCompiler/PlumeCodeTree.h>

// Plume 코드(HLSL 함수 본문 부분집합) 구문 분석이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d3). Plume.CustomCode 노드 낮추기(PU4d4)와 편집기 코드
// 진단(PU19)이 쓴다.
//
// 사용 예:
//   auto tree = ParsePlumeCode("if (a > 0) { b = a; } else b = -a;", PlumeCodeForm::Body,
//                              allocator);
//   if (!tree) { return tree.Error(); }                 // 할당 실패뿐이다
//   if (!tree.Value().diagnostics.IsEmpty()) { /* 구문 결함: 위치와 code */ }
//
// 인자:
// - code: 원문(UTF-8). 나무가 원문을 빌린다.
// - form: 원문의 꼴(PlumeCodeForm). 나무의 form이 고른 꼴이다(결함이 있어도).
// - allocator: 나무 배열과 임시 낱말 배열의 allocator.
//
// 오류: 할당 실패(OutOfMemory 등 allocator 오류)만 Result 오류다. 구문 결함은 나무의
// diagnostics다(CodeSyntax·CodeUnsupported·CodeExpressionStatement·CodeTooDeep). 스레드: 공유
// 상태가 없다.
namespace rocks {

// 이름(식별자) 길이 상한(byte)이다. 넘으면 CodeSyntax다.
inline constexpr usize PlumeCodeMaxNameBytes = 255;
// 중첩 깊이 상한이다. 깊이는 괄호 식·호출·생성자·캐스트·index·단항·삼항·블록·if·for마다 하나다.
// 넘으면 CodeTooDeep이다(재귀 파서의 stack 보호 — 깊이 하나에 파서 frame 수는 이항 연산 수와
// 무관하게 정해져 있다).
inline constexpr uint32 PlumeCodeMaxDepth = 256;
// for 펼침 반복 수 상한이다(6.6절 VM 명령 상한을 지키는 묶음 — 넘으면 CodeLoopLimit).
inline constexpr uint32 PlumeCodeMaxUnrolledIterations = 256;

ROCKS_PLUMECOMPILER_API Result<PlumeCodeTree> ParsePlumeCode(StringView code, PlumeCodeForm form,
                                                             Allocator& allocator) noexcept;

} // namespace rocks
