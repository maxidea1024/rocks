#pragma once

#include <Core/Result.h>

namespace rocks {

namespace config {
class ConfigContext;
} // namespace config

// 이 모듈의 설정과 CVar를 등록한다(Docs/Design/SmartObject 3.1·4.2절). 모듈의 RegisterSettings가
// 설정 파일을 읽기 전에 부른다. 오류: 등록 오류 그대로.
ROCKS_SMARTOBJECTS_API Result<void>
RegisterSmartObjectSettings(config::ConfigContext& context) noexcept;

// 시작하는 World가 Smart Object를 쓰는지다(CVar smart_object.enabled — 4.2절).
bool AreSmartObjectsEnabled() noexcept;

// 게임플레이 디버거의 항목이 객체를 그리는 거리(cm)다(CVar smart_object.debugger_distance —
// Docs/Design/GameplayDebugger 4.4절).
double SmartObjectDebuggerDistance() noexcept;

// 등록한 객체의 상자를 그리는지다(CVar smart_object.draw — 8.4절).
bool AreSmartObjectsDrawn() noexcept;

} // namespace rocks
