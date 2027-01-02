#pragma once

#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Gameplay/WorldHapticOptions.h>

namespace rocks {

// GameplayWorldSubsystem::SpawnHapticAttached의 선택이다(UE SpawnForceFeedbackAttached의 인자 —
// Docs/Design/InputActions 10.6절).
//
// 사용 예(엔진 소켓에서 계속):
//   (void)gameplay->SpawnHapticAttached(vehicleMesh, rumble,
//                                       {.socket = "Engine", .playback = {.looping = true}});
struct HapticAttachOptions {
    // 붙일 소켓이다. 비거나 없는 이름이면 attachTo 자신이다. 부르는 동안만 유효하면 된다.
    StringView socket{};
    // 시작할 월드 자리(cm)다. 붙은 뒤에는 그 간격으로 따라간다. 비면 소켓의 자리다.
    // 정하면 소켓의 크기가 0이거나 비틀렸을 때 InvalidArgument다(지금 자리를 지킬 수 없다).
    Optional<Transform> place{};
    // 참이면 붙인 Actor가 사라질 때 진동도 멈춘다. 거짓이면 한 번짜리는 그 자리에서 끝까지 낸다.
    bool stopWhenOwnerDestroyed = false;
    WorldHapticOptions playback{};
};

} // namespace rocks
