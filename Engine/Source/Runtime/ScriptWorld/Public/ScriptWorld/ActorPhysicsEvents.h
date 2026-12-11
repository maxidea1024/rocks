#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 엔진 Actor 물리 이벤트의 안정 ID와 순서다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.14절 f3e-D5
// — SL 5.2절, LevelScript LD9). C++ Event 필드가 아닌 host 정의 이벤트라 reflection ID 목록에 없다.
// 엔진 schema는 Actor `events`에 이 이름과 ID를 싣는다. 인자는 같은 이름 hook과 같다:
//   TriggerEntered(other: Actor, trigger: PrimitiveComponent)   — 겹침 시작
//   TriggerExited(other: Actor, trigger: PrimitiveComponent)    — 겹침 끝
//   CollisionEntered(other: Actor, hit: HitResult)              — 접촉 시작
//   CollisionExited(other: Actor, hit: HitResult)               — 접촉 끝(hit는 기본값)
// 다른 객체가 `on Gate.TriggerEntered(other: Actor) { ... }`로 받는다. ScriptSession이 runtime을
// 만들 때 정의하고, ScriptWorld 물리 batch가 그 Actor의 hook 다음에 발행한다.
namespace actor_physics_events {

inline constexpr Guid TriggerEnteredId{0x1b5504b0db1c4004ull, 0xad1e49f760d00b7dull};
inline constexpr Guid TriggerExitedId{0x27fe4e7040a5476dull, 0xa96b4b045802fc82ull};
inline constexpr Guid CollisionEnteredId{0xe200926fbafa47b3ull, 0xb8a3e5527f876dbbull};
inline constexpr Guid CollisionExitedId{0x2543987c9ba0486dull, 0xa013c25b98512232ull};

// 이벤트 수다(ScriptPhysicsHook 순서 — TriggerEnter·TriggerExit·CollisionEnter·CollisionExit).
inline constexpr uint32 Count = 4;

} // namespace actor_physics_events

} // namespace rocks
