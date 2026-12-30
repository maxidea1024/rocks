#pragma once

#include <Config/CVar.h>

// 장면 조립이 읽는 그림자 CVar다(Docs/Design/Renderer 30.6.10절 RS7e4c). 정의·등록은
// WorldIntegrationSettings.cpp다.
namespace rocks::shadow_settings {

// UE r.Shadow.ForceSingleSampleShadowingFromStationary 기본값(0)이다.
inline constexpr bool DefaultForceSingleSampleStationary = false;

extern CVar<bool> ForceSingleSampleStationaryVar;

} // namespace rocks::shadow_settings
