#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 리스너가 리버브 존 밖에 있을 때의 리버브다(UE FReverbSettings — Docs/Design/AudioSystem 3.63.11절
// AU11e). WorldSettings::defaultReverb의 형이다. 저장하는 값이고, 재생이 쓰는 값은
// ReverbSettingsValue(AudioAssets)다.
//
// 예: 레벨 전체에 약한 홀 리버브를 준다.
//   settings.defaultReverb.preset = hallPreset;   // ReverbPreset 에셋
//   settings.defaultReverb.volume = 0.3f;
ROCKS_STRUCT()
struct WorldReverbSettings {
    ROCKS_GENERATED_BODY()

    explicit WorldReverbSettings(Allocator& allocator) noexcept : preset(allocator) {
    }

    // 끄면 존 밖에서 리버브가 없다.
    ROCKS_PROPERTY(Edit, Category = "Reverb Settings",
                   Help = "Apply this reverb while the listener is outside every reverb zone.")
    bool apply = true;
    // ReverbPreset 에셋이다(다른 형식이면 읽지 못한 것으로 본다). 비었으면 리버브가 없다.
    ROCKS_PROPERTY(Edit, Category = "Reverb Settings", Help = "Reverb preset asset to use.")
    SoftObjectRef<Object> preset;
    ROCKS_PROPERTY(Edit, Category = "Reverb Settings", Min = 0, Max = 1,
                   Help = "Level of the reverb.")
    float volume = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Reverb Settings", Min = 0, Units = "Seconds",
                   Help = "Time to fade from the current reverb to this one.")
    float fadeTime = 2.0f;
};

} // namespace rocks
