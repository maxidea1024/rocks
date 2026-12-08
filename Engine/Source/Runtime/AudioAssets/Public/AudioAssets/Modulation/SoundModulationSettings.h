#pragma once

#include <AudioAssets/Modulation/ModulationRouting.h>
#include <AudioAssets/Modulation/SoundModulationData.h>
#include <AudioAssets/Modulation/SoundModulationDestination.h>

// 대상 넷의 설정과 routing이다(Docs/Design/AudioSystem 3.53.2·3.53.4절, UE
// FSoundModulationDefaultRoutingSettings — 사운드 층). 재생 층(PlayOptions·AudioComponent)은 같은
// 모양의 평탄화 값(SoundModulationValue)을 쓴다.
//
// 참조 struct다: 에셋 객체의 직접 필드로만 둔다.
namespace rocks {

ROCKS_STRUCT()
struct SoundModulationSettings {
    ROCKS_GENERATED_BODY()

    explicit SoundModulationSettings(Allocator& allocator) noexcept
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
    ROCKS_PROPERTY(Edit, Category = "Modulation")
    ModulationRouting volumeRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation")
    ModulationRouting pitchRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Highpass Routing")
    ModulationRouting highPassRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Lowpass Routing")
    ModulationRouting lowPassRouting = ModulationRouting::Inherit;
};

// 평탄화 값이다. 오류: 비유한 값·routing 범위 밖 InvalidArgument, 목록 평탄화 오류.
ROCKS_AUDIOASSETS_API Result<void>
MakeSoundModulationValue(const SoundModulationSettings& settings, SoundModulationValue& out,
                         Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access) noexcept;

} // namespace rocks
