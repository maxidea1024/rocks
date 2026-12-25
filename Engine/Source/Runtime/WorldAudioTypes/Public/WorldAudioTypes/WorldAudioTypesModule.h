#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// WorldAudioTypes 모듈의 리플렉션 형식(ZoneInteriorSettings, WorldReverbSettings)을 등록한다(생성
// 함수 rocks::generated::WorldAudioTypes::RegisterModuleTypes를 부른다 — Docs/Design/AudioSystem
// 3.63.11절). World와 EngineAudio의 등록이 의존 모듈로 먼저 부르므로 직접 부를 일은 이 모듈만 쓰는
// 시험뿐이다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_WORLDAUDIOTYPES_API Result<void>
RegisterWorldAudioTypesTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
