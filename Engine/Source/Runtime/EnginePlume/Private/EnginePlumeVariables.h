#pragma once

#include <Base/Types.h>
#include <Config/CVar.h>
#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// EnginePlume 모듈의 CVar다.
namespace engine_plume_variables {

// DebugDrawPort 그리기를 켜고 끈다(UE fx.Niagara.DebugDraw.Enabled — Docs/Design/Plume/
// 09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.5절). 0이면 즉시 함수와 지속 도형이 선을 더하지
// 않고, 뒤 tick이 넘긴 선을 비운다.
extern ROCKS_ENGINEPLUME_API CVar<int32> DebugDrawEnabledVar;

// 콘솔 영역 `plume`과 위의 CVar를 등록한다. 모듈의 RegisterSettings가 부른다. 오류: 등록 오류
// 그대로.
ROCKS_ENGINEPLUME_API Result<void> Register(config::ConfigContext& context) noexcept;

} // namespace engine_plume_variables
} // namespace rocks
