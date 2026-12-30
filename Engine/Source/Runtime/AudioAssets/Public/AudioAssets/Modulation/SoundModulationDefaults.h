#pragma once

#include <AudioAssets/Modulation/SoundModulationData.h>
#include <AudioAssets/Modulation/SoundModulationDestination.h>

// 대상 넷의 설정이다(Docs/Design/AudioSystem 3.53.2절, UE FSoundModulationDefaultSettings — 분류
// 층, routing 없음). 기본값은 Volume 0 dB, Pitch 0 반음, HighPass 20 Hz, LowPass 20000 Hz다.
//
// 참조 struct다: 에셋 객체의 직접 필드로만 둔다.
namespace rocks {

ROCKS_STRUCT()
struct SoundModulationDefaults {
    ROCKS_GENERATED_BODY()

    explicit SoundModulationDefaults(Allocator& allocator) noexcept
        : volume(allocator), pitch(allocator), highPass(allocator), lowPass(allocator) {
        highPass.value = audio::ControlMinFilterFrequency;
        lowPass.value = audio::ControlMaxFilterFrequency;
    }

    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Volume")
    SoundModulationDestination volume;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Pitch")
    SoundModulationDestination pitch;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Highpass")
    SoundModulationDestination highPass;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Lowpass")
    SoundModulationDestination lowPass;
};

// 평탄화 값이다(routing은 Inherit). 오류: 비유한 값 InvalidArgument, 목록 평탄화 오류.
ROCKS_AUDIOASSETS_API Result<void>
MakeSoundModulationValue(const SoundModulationDefaults& settings, SoundModulationValue& out,
                         Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access) noexcept;

} // namespace rocks
