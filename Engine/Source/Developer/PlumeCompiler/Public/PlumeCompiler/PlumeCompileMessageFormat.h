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

} // namespace rocks
