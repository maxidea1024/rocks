#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/AudioMixerTypes.h>
#include <Audio/ConvolutionEffect.h>
#include <AudioAssets/ImpulseResponseData.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

// 버스 효과 프리셋의 열거·값 struct·스냅숏이다(Docs/Design/AudioSystem 3.47.6절 AU7g2b — UE
// FSubmixEffectEQBand·FSubmixEffectDynamicsProcessorSettings의 열거·FSubmixEffectDynamicProcessor
// FilterSettings).
namespace rocks {

// dynamics 처리 모드다(UE ESubmixEffectDynamicsProcessorType).
ROCKS_ENUM()
enum class BusDynamicsType : uint8 {
    Compressor,
    Limiter,
    Expander,
    Gate,
    UpwardsCompressor
};

// 엔벌로프 peak 모드다(UE ESubmixEffectDynamicsPeakMode — 순서 그대로).
ROCKS_ENUM()
enum class BusDynamicsPeakMode : uint8 {
    MeanSquared,
    RootMeanSquared,
    Peak
};

// 채널 link 모드다(UE ESubmixEffectDynamicsChannelLinkMode).
ROCKS_ENUM()
enum class BusDynamicsLinkMode : uint8 {
    Disabled,
    Average,
    Peak
};

// key 원천이다(UE ESubmixEffectDynamicsKeySource — Default·Submix. Audio Bus는 AU10).
ROCKS_ENUM()
enum class BusDynamicsKeySource : uint8 {
    // 버스 자기 입력이 key다.
    Default,
    // keyBus의 출력이 key다(UE Submix).
    Bus
};

// convolution 분할 크기다(UE ESubmixEffectConvolutionReverbBlockSize — Rocks 기본 256, 3.56.5절).
ROCKS_ENUM()
enum class ConvolutionBlockSize : uint8 {
    Frames256,
    Frames512,
    Frames1024
};

// 분할 크기의 frame 수다(범위 밖 값은 0 — 값 검사가 InvalidArgument로 본다).
ROCKS_AUDIOASSETS_API uint32 ConvolutionBlockFrames(ConvolutionBlockSize size) noexcept;

// EQ 밴드다(UE FSubmixEffectEQBand 기본값 — 범위는 audio::MinEqFrequency 등).
ROCKS_STRUCT()
struct BusEqBand {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Equalizer") bool enabled = false;
    ROCKS_PROPERTY(Edit, Category = "Equalizer", DisplayName = "Cutoff Frequency", Min = 20,
                   Max = 20000, SliderMax = 15000, Units = "Hertz", EnableIf = "enabled")
    float frequency = 500.0f;
    ROCKS_PROPERTY(Edit, Category = "Equalizer", DisplayName = "Bandwidth (octaves)", Min = 0.1,
                   Max = 2, EnableIf = "enabled")
    float bandwidth = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Equalizer", DisplayName = "Gain (dB)", Min = -90, Max = 20,
                   EnableIf = "enabled")
    float gainDb = 0.0f;
};

// dynamics key shelf다(UE FSubmixEffectDynamicProcessorFilterSettings — cutoff [20, 20000] Hz, gain
// [−60, 6] dB).
ROCKS_STRUCT()
struct BusDynamicsShelf {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Filter") bool enabled = false;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Cutoff", Min = 20, Max = 20000,
                   Units = "Hertz", EnableIf = "enabled")
    float cutoffHz = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Filter", DisplayName = "Gain (dB)", Min = -60, Max = 6,
                   EnableIf = "enabled")
    float gainDb = 0.0f;
};

// 효과 하나의 값 스냅숏이다(프리셋 키·믹서 효과 값·key 버스 키 — 0이면 입력이 key). Convolution은
// 생성 값(layout)과 IR 스냅숏(null이면 wet 무음 — UE와 같다)을 함께 싣는다(3.56.5절 — 엔진은
// layout· IR 주소가 다르면 효과를 새로 만든다).
struct BusEffectValue {
    uint64 presetKey = 0;
    audio::AudioEffectParams params;
    uint64 keyBusKey = 0;
    audio::ConvolutionEffectLayout convolutionLayout;
    ImpulseResponseRef impulse;
};

// 버스 효과 체인 스냅숏이다(앞 count개 — 게임 스레드가 만들고 제어 pipe가 공유 참조로 읽는다).
// serial은 값을 만든 때의 생성 번호다(NextMixBusSerial — 프리셋 값 갱신과 선후를 가린다, 0이면
// 재정의 명령을 낸 때로 본다).
struct BusEffectChainValue {
    uint64 serial = 0;
    uint32 count = 0;
    BusEffectValue entries[audio::MaxBusEffects];
    bool autoDisable = true;
    float autoDisableTime = 0.1f;
};

using BusEffectChainRef = SharedPtr<const BusEffectChainValue>;

// 자동 비활성 시간의 범위(s)다(UE AutoDisableTime — 0.1 기본, UI 상한을 검사로 옮김).
inline constexpr float DefaultBusAutoDisableTime = 0.1f;
inline constexpr float MaxBusAutoDisableTime = 600.0f;

// 효과 값 하나의 검사다(제어 pipe가 그대로 효과를 만들 수 있는지 — 3.47.6절). 프리셋 키 0, 값 검사
// 실패(ValidateAudioEffectParams), dynamics가 아닌 효과의 key 버스, Convolution의 분할 크기 밖·IR
// 값 오류(ValidateImpulseResponseData — 표본 없음은 NotReady), Convolution이 아닌 효과의 IR은
// InvalidArgument다.
ROCKS_AUDIOASSETS_API Result<void> ValidateBusEffectValue(const BusEffectValue& value) noexcept;

// 체인 스냅숏 검사다. 효과 수 초과 CapacityExceeded, 효과 값 오류·자동 비활성 시간이 [0,
// MaxBusAutoDisableTime] s 밖이면 InvalidArgument다.
ROCKS_AUDIOASSETS_API Result<void>
ValidateBusEffectChainValue(const BusEffectChainValue& chain) noexcept;

} // namespace rocks
