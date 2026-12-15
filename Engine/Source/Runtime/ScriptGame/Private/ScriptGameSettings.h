#pragma once

#include <Config/CVar.h>
#include <Core/Text/String.h>

namespace rocks {

namespace script_game_detail {

// `script.program_file` — Sparks 프로그램 목록 경로(부팅 값, Docs/Design/ScriptRuntime/
// 34-EI6e.ko.md e-D5). 비면 실행 파일 폴더 기준 기본 경로다.
extern BootCVar<String> ProgramFileVar;

} // namespace script_game_detail

} // namespace rocks
