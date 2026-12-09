#pragma once

#include <Config/CVar.h>

// 렌더 LOD 공용 CVar다(Docs/Design/EngineRuntime 38.12절). 정의·등록은
// WorldIntegrationSettings.cpp다. 렌더 정적 메시 LOD도 같은 이름을 읽는다(중복 등록 금지).
namespace rocks::render_lod_settings {

// UE r.ForceLOD 기본값이다(−1이면 고정하지 않는다).
inline constexpr int32 DefaultForceLod = -1;

extern CVar<int32> ForceLodVar;

} // namespace rocks::render_lod_settings
