#pragma once

#include <AudioAssets/BusEffectTypes.h>
#include <AudioAssets/SoundEffectPreset.h>

// 소리마다 거는 dynamics 프리셋이다(Docs/Design/AudioSystem 3.72.4절, UE
// USourceEffectDynamicsProcessorPreset). 버스 것과 달리 key가 없고 peak 기본값이 RMS다. UE의
// bBypass는 UE 코드가 읽지 않는다. 체인 칸의 bypass 하나만 둔다(07장).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API SoundDynamicsPreset final : public SoundEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit SoundDynamicsPreset(Allocator& allocator) noexcept : SoundEffectPreset(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Type")
    BusDynamicsType type = BusDynamicsType::Compressor;
    ROCKS_PROPERTY(Edit, Category = "Dynamics")
    BusDynamicsPeakMode peakMode = BusDynamicsPeakMode::RootMeanSquared;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Look Ahead (ms)", Min = 0, Max = 50)
    float lookAheadMs = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Attack Time (ms)", Min = 1,
                   Max = 300, SliderMax = 200)
    float attackMs = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Release Time (ms)", Min = 20,
                   Max = 5000)
    float releaseMs = 100.0f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", DisplayName = "Threshold (dB)", Min = -60, Max = 0)
    float thresholdDb = -6.0f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", Min = 1, Max = 20) float ratio = 1.5f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", DisplayName = "Knee Bandwidth (dB)", Min = 0,
                   Max = 20)
    float kneeBandwidthDb = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Input Gain (dB)", Min = -12, Max = 20)
    float inputGainDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Output Gain (dB)", Min = 0, Max = 20)
    float outputGainDb = 0.0f;
    // 켜면 두 채널의 평균으로, 끄면 채널마다 따로 잰다.
    ROCKS_PROPERTY(Edit, Category = "Dynamics") bool stereoLinked = true;
    ROCKS_PROPERTY(Edit, Category = "Response") bool analogMode = true;

    Result<void> MakeEffectValue(SoundEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
