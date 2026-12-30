#pragma once

#include <Config/CVar.h>
#include <Core/Text/String.h>

namespace rocks {

namespace save_game_detail {

// `save.directory` — 저장 폴더다(부팅 값, Docs/Design/SaveGame.ko.md SV-D8).
extern BootCVar<String> DirectoryVar;

} // namespace save_game_detail

} // namespace rocks
