#pragma once

#include <Object/RuntimeTypeOps.h>

// ScriptWorldSubsystem의 수명 진입 도우미다(WorldService·스크립트 객체 host 공용 — 공개 API가
// 아니다). 정의는 ScriptWorldSubsystem.cpp에 있다.
namespace rocks {

class World;

namespace detail {

// hook의 로그 이름이다("Awake" 등).
const char* ServiceHookName(ExternalLifecycleHook hook) noexcept;

// WorldService·스크립트 객체 수명 진입의 인자다(f2b-D5 — World의 Actor 수명 진입과 같은 판정:
// 디버그 단일 스텝 프레임은 pause가 아니다).
ExternalLifecycleCall ServiceCall(const World& world, ExternalLifecycleHook hook) noexcept;

// 스크립트 객체 host가 부르지 않는 hook이다(so-D4·so-D8 — 있으면 만들기를 거부하고 reload에서는
// Error로 알린다).
inline constexpr uint32 UnrunScriptObjectHooks =
    ExternalLifecycleHookBit(ExternalLifecycleHook::Start) |
    ExternalLifecycleHookBit(ExternalLifecycleHook::Tick) |
    ExternalLifecycleHookBit(ExternalLifecycleHook::FixedTick) |
    ExternalLifecycleHookBit(ExternalLifecycleHook::LateTick);

} // namespace detail

} // namespace rocks
