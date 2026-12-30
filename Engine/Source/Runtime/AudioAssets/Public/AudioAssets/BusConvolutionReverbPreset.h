#pragma once

#include <AudioAssets/BusEffectPreset.h>
#include <AudioAssets/ImpulseResponse.h>

// 버스 convolution 리버브 프리셋이다(Docs/Design/AudioSystem 3.56.5절, UE
// USubmixEffectConvolutionReverbPreset — FSubmixEffectConvolutionReverbSettings 필드·기본값·범위,
// 이름은 Rocks식). 값은 dB를 선형으로 바꾸고(wet·dry [−96, 0] dB, rear bleed [−60, 15] dB), IR의
// normalizationVolumeDb를 normalization 이득으로 싣는다.
namespace rocks {

// wet·dry(dB)와 rear bleed(dB)의 범위다(UE ClampMin/ClampMax).
inline constexpr float MinConvolutionLevelDb = -96.0f;
inline constexpr float MaxConvolutionLevelDb = 0.0f;
inline constexpr float MinConvolutionRearBleedDb = -60.0f;
inline constexpr float MaxConvolutionRearBleedDb = 15.0f;

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API BusConvolutionReverbPreset final : public BusEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusConvolutionReverbPreset(Allocator& allocator) noexcept
        : BusEffectPreset(allocator) {
    }

    // IR이다(하드 참조 — 프리셋과 같이 로드된다). 비면 wet이 무음이다(UE).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset") ObjectRef<ImpulseResponse> impulseResponse;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset", DisplayName = "Wet Volume (dB)", Min = -96,
                   Max = 0)
    float wetVolumeDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset", DisplayName = "Dry Volume (dB)", Min = -96,
                   Max = 0)
    float dryVolumeDb = -96.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset") bool bypass = false;
    // 버스 입력을 IR 채널 배치로 섞는다(UE bMixInputChannelFormatToImpulseResponseFormat).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset",
                   DisplayName = "Mix Input Channel Format To Impulse Response Format",
                   EnableIf = "!bypass")
    bool mixInputToImpulse = true;
    // convolution 출력을 버스 배치로 섞는다(UE bMixReverbOutputToOutputChannelFormat).
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset",
                   DisplayName = "Mix Reverb Output To Output Channel Format", EnableIf = "!bypass")
    bool mixOutputToOutput = true;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset|Surround",
                   DisplayName = "Surround Rear Channel Bleed (dB)", Min = -60, Max = 15,
                   EnableIf = "mixOutputToOutput && !bypass")
    float rearBleedDb = -60.0f;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset|Surround",
                   DisplayName = "Invert Rear Channel Bleed Phase",
                   EnableIf = "mixOutputToOutput && !bypass")
    bool invertRearBleedPhase = false;
    ROCKS_PROPERTY(Edit, Category = "Bus Effect Preset|Surround",
                   DisplayName = "Surround Rear Channel Flip",
                   EnableIf = "mixOutputToOutput && !bypass")
    bool rearFlip = false;
    // 분할 크기다(UE BlockSize 기본 1024 — Rocks 기본 256, 07장).
    ROCKS_PROPERTY(Edit, Advanced, Category = "Bus Effect Preset")
    ConvolutionBlockSize blockSize = ConvolutionBlockSize::Frames256;

    // 값 오류: 범위 밖 dB·분할 크기 InvalidArgument, IR을 찾지 못함 InvalidArgument, IR 표본이 아직
    // 없음 NotReady(원인 Warning을 남긴다 — 3.56.4절), IR 스냅숏 오류.
    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
