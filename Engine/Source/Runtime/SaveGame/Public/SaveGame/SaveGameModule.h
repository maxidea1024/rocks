#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// SaveGame 모듈의 리플렉션 타입(SaveData)을 registration에 등록한다. 이미 등록되어 있으면 아무것도
// 하지 않는다. SaveData를 파생한 게임 클래스를 등록하기 전에 부른다. 실패: ModuleRegistration의
// 오류.
//
// 사용 예:
//   if (auto registered = RegisterSaveGameTypes(registration); !registered) { return registered; }
ROCKS_SAVEGAME_API Result<void> RegisterSaveGameTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
