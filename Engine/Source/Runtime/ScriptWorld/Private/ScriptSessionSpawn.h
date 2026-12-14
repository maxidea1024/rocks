#pragma once

#include <Core/Result.h>

// script session의 내장 Actor·component 생성 지원이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md
// 29.23절 b4-D2, 29.25절 b5-D3): host 정의 엔진 함수 `World.SpawnActor(type: Class<Actor>, at:
// Transform): Result<Actor>`와 `actor.AddComponent(type: Class<Component>): Result<Component>`를
// runtime에 정의한다. 부름은 session이 묶인 World에 spawn 범위 안에서 객체를 만든다(새 객체의
// Awake·Enable은 부른 조각 안에서 중첩으로 돈다). 상태가 없고 session을 함수 문맥으로 쓴다. 공개
// API가 아니다.
namespace rocks {

class ScriptRuntime;
class ScriptSession;

namespace detail {

// runtime에 `World.SpawnActor`·`Actor.AddComponent`를 정의한다(BindWorld가 모듈 등록 전에 부른다 —
// session은 runtime보다 오래 산다). 오류는 정의 오류다(이미 있음 AlreadyExists, 표 가득
// CapacityExceeded, 할당 실패 — 원인은 host 로그).
Result<void> InstallSpawnSupport(ScriptRuntime& runtime, ScriptSession& session) noexcept;

} // namespace detail

} // namespace rocks
