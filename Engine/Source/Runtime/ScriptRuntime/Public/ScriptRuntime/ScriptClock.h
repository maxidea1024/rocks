#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ModuleRegistration.h>

// Sparks 언어 enum `Clock`의 엔진 값 형식이다(Docs/Design/ScriptRuntime/23-EI5g.ko.md 27.5절
// g3-D1).
namespace rocks {

// 스크립트 `Clock` 필드·struct 멤버·컨테이너 원소의 엔진 저장 칸이다(저장·편집·복제가 이 enum으로
// 본다). 열거자 순서는 VM case 번호와 같다. 스크립트에는 따로 노출하지 않는다(Sparks 이름은 언어
// `Clock`이다 — ScriptType을 붙이면 같은 값에 이름이 둘이 된다).
ROCKS_ENUM()
enum class ScriptClock : uint8 {
    // 게임 시계다(pause·시간 배율을 따른다 — `Delay(s, Clock.Game)`, `Time.Delta`).
    Game = 0,
    // UI 시계다(World의 unscaled 시간 — pause·배율 무관, `Time.UiDelta`).
    UI = 1
};

// ScriptRuntime 모듈의 리플렉션 타입(ScriptClock)을 registration에 등록한다. 이미 등록되어 있으면
// 아무것도 하지 않는다. `Clock` 필드·멤버가 있는 Sparks 모듈을 등록하기 전에 부른다(ScriptWorld의
// 생성 등록이 의존 모듈로 먼저 부르므로 RegisterScriptWorldTypes를 부르면 따로 부르지 않는다).
// 실패: ModuleRegistration의 오류.
//
// 사용 예:
//   if (auto registered = RegisterScriptRuntimeTypes(registration); !registered) {
//       return registered;
//   }
ROCKS_SCRIPTRUNTIME_API Result<void>
RegisterScriptRuntimeTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
