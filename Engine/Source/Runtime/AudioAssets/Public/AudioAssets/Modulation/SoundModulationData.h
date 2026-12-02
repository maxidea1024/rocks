#pragma once

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <AudioAssets/Modulation/ModulationRouting.h>

// 재생·분류 대상 설정의 평탄화 값이다(Docs/Design/AudioSystem 3.53.2·3.53.4절, UE
// FSoundModulationDefaultRoutingSettings). SoundPlayable·분류 사슬·재생 옵션이 싣는다.
namespace rocks {

// 대상 하나다: 기본 단위 값(dB·반음·Hz), routing(분류 층은 쓰지 않는다), 모듈레이터.
struct SoundModulationDestinationValue {
    float value = 0.0f;
    ModulationRouting routing = ModulationRouting::Inherit;
    ControlModulatorList modulators;
};

// 대상 넷의 기본 단위 값이다(UE FSoundModulationDefaultSettings — Volume 0 dB, Pitch 0 반음,
// HighPass 20 Hz, LowPass 20000 Hz).
ROCKS_AUDIOASSETS_API float
DefaultModulationDestinationValue(audio::ControlDestination destination) noexcept;

// 대상 넷(색인 = audio::ControlDestination)이다.
struct SoundModulationValue {
    SoundModulationValue() noexcept {
        for (uint32 index = 0; index < audio::ControlDestinationCount; ++index) {
            destinations[index].value =
                DefaultModulationDestinationValue(static_cast<audio::ControlDestination>(index));
        }
    }

    SoundModulationDestinationValue& operator[](audio::ControlDestination destination) noexcept {
        return destinations[static_cast<uint32>(destination)];
    }

    const SoundModulationDestinationValue&
    operator[](audio::ControlDestination destination) const noexcept {
        return destinations[static_cast<uint32>(destination)];
    }

    // 모듈레이터가 하나라도 있는지다.
    bool HasModulators() const noexcept {
        for (const SoundModulationDestinationValue& destination : destinations) {
            if (destination.modulators.count != 0) {
                return true;
            }
        }

        return false;
    }

    SoundModulationDestinationValue destinations[audio::ControlDestinationCount];
};

// 값 검사다: 비유한 기본값, routing 범위 밖, 모듈레이터 null·검사 실패(InvalidArgument).
ROCKS_AUDIOASSETS_API Result<void>
ValidateSoundModulationValue(const SoundModulationValue& value) noexcept;

} // namespace rocks
