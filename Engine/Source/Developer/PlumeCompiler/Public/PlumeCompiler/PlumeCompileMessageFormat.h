#pragma once

#include <Localization/Text.h>
#include <PlumeCompiler/PlumeCompileMessage.h>

// 컴파일 메시지를 화면 문구로 만든다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e5). 문구는 code의 Loc(키 Plume.Compile.<code>, 원문은
// PlumeCompileMessageText의 영어 틀)이고 {Name} 자리에 subject가 번역하지 않는 값으로 들어간다.
// 모르는 code면 빈 Text다. 편집기 메시지 목록·스택 문제 표시(PU16·PU17)가 쓴다.
//
// 사용 예:
//   for (const PlumeCompileMessage& message : compiled.messages) {
//       list.Add(FormatPlumeCompileMessage(message), message.severity);
//   }
namespace rocks {

ROCKS_PLUMECOMPILER_API Text FormatPlumeCompileMessage(const PlumeCompileMessage& message) noexcept;

// message의 영어 문구 틀(Loc 원문 — ICU 서식)이다. 보통은 PlumeCompileMessageText(code)와 같고
// ScriptDeprecated만 detail·suggestion 유무로 UE 넷 중 하나를 고른다({Detail}·{Suggestion} 자리).
// 영어 쿠킹 로그처럼 번역 없이 원문이 필요한 곳이 쓴다. 모르는 code면 빈 문자열이다.
ROCKS_PLUMECOMPILER_API StringView
PlumeCompileMessageSourceText(const PlumeCompileMessage& message) noexcept;

} // namespace rocks
