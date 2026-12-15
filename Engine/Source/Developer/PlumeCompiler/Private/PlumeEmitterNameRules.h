#pragma once

#include <Core/Text/StringView.h>

// 이미터 이름 규칙이다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e1
// — PUD89). 단계 컴파일(CompilePlumeScript)과 시스템 합성(CompilePlumeSystem)이 함께 쓴다.
namespace rocks::plume_compiler_detail {

// 이미터 이름이 식별자 꼴(첫 글자 ASCII 영문자·_, 나머지 영문자·숫자·_)이고 예약 이름공간 첫
// 마디(대소문자 무시)가 아닌가.
bool PlumeValidEmitterName(StringView name) noexcept;

} // namespace rocks::plume_compiler_detail
