#pragma once

#include <Audio/ControlModulationMath.h>
#include <AudioAssets/Modulation/ControlModulator.h>
#include <AudioAssets/Modulation/ModulationRouting.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 컴포넌트의 모듈레이션 대상 하나다(Docs/Design/AudioSystem 3.63.15절, UE
// FSoundModulationDestinationSettings). SoundModulationDestination과 같은 모양이지만 World 객체가
// 가질 수 있게 모듈레이터를 소프트 참조로 둔다.
ROCKS_STRUCT()
struct ComponentModulationDestination {
    ROCKS_GENERATED_BODY()

    explicit ComponentModulationDestination(Allocator& allocator) noexcept : modulators(allocator) {
    }

    // 기본 단위 값이다(Volume dB, Pitch 반음, HighPass·LowPass Hz). Volume은 −60–0 dB,
    // 필터는 20–20000 Hz 밖이면 그 범위로 잘린다. 유한하지 않으면 설정 전체를 쓰지 않고 Warning을
    // 남긴다.
    ROCKS_PROPERTY(Edit, Category = "Modulation",
                   Help = "Base value in the destination unit: decibels for volume, semitones for "
                          "pitch, hertz for filter cutoffs.")
    float value = 0.0f;
    // 빈 참조와 되풀이는 건너뛴다(8 = MaxDestinationModulators).
    ROCKS_PROPERTY(Edit, Category = "Modulation", MaxElements = 8,
                   Help = "Modulators mixed with the base value.")
    Array<SoftObjectRef<ControlModulator>> modulators;
};

// 컴포넌트의 모듈레이션 대상 넷과 라우팅이다(UE FSoundModulationDefaultRoutingSettings —
// AudioComponent::modulation). 라우팅이 Inherit인 대상은 사운드 것을 쓴다.
ROCKS_STRUCT()
struct ROCKS_ENGINEAUDIO_API ComponentModulationSettings {
    ROCKS_GENERATED_BODY()

    explicit ComponentModulationSettings(Allocator& allocator) noexcept
        : volume(allocator), pitch(allocator), highPass(allocator), lowPass(allocator) {
        highPass.value = audio::ControlMinFilterFrequency;
        lowPass.value = audio::ControlMaxFilterFrequency;
    }

    // allocator로 깊이 복사한다. 오류: 할당 실패.
    Result<ComponentModulationSettings> TryClone(Allocator& allocator) const noexcept;

    // 대상 하나다(색인 = audio::ControlDestination).
    const ComponentModulationDestination& Destination(uint32 index) const noexcept;
    ModulationRouting Routing(uint32 index) const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Volume")
    ComponentModulationDestination volume;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Pitch")
    ComponentModulationDestination pitch;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Highpass")
    ComponentModulationDestination highPass;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Lowpass")
    ComponentModulationDestination lowPass;
    ROCKS_PROPERTY(Edit, Category = "Modulation",
                   Help = "How the volume modulators combine with those of the sound.")
    ModulationRouting volumeRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation",
                   Help = "How the pitch modulators combine with those of the sound.")
    ModulationRouting pitchRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Highpass Routing",
                   Help = "How the highpass modulators combine with those of the sound.")
    ModulationRouting highPassRouting = ModulationRouting::Inherit;
    ROCKS_PROPERTY(Edit, Category = "Modulation", DisplayName = "Lowpass Routing",
                   Help = "How the lowpass modulators combine with those of the sound.")
    ModulationRouting lowPassRouting = ModulationRouting::Inherit;
};

// 저장된 모듈레이터 하나의 로드 결과다. 자리 번호는 slot 순서와 같다. 로드 전이나 실패면 값이 비어
// 있다.
struct ComponentModulatorAsset {
    AssetId asset;
    ControlModulatorRef modulator;
};

} // namespace rocks
