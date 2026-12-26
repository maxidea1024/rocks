#pragma once

#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>

namespace rocks {

// AudioWorldSubsystem::SpawnSoundAttached의 선택이다(UE UGameplayStatics::SpawnSoundAttached의 인자
// — Docs/Design/AudioSystem 3.35.8절).
//
// 사용 예(총구에서 작게):
//   (void)audio->SpawnSoundAttached(weaponMesh, shot, {.socket = "Muzzle", .volume = 0.5f});
struct SoundAttachOptions {
    // 붙일 소켓이다. 비거나 없는 이름이면 attachTo 자신이다. 부르는 동안만 유효하면 된다.
    StringView socket{};
    // 시작할 월드 자리(cm)다. 붙은 뒤에는 그 간격으로 따라간다. 비면 소켓의 자리다.
    // 정하면 소켓의 크기가 0이거나 비틀렸을 때 InvalidArgument다(지금 자리를 지킬 수 없다).
    Optional<Transform> place{};
    // 사운드의 값에 곱한다(AudioComponent::volumeMultiplier·pitchMultiplier와 범위가 같다).
    float volume = 1.0f;
    float pitch = 1.0f;
};

} // namespace rocks
