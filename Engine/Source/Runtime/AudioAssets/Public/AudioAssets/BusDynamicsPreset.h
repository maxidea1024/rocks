#pragma once

#include <AudioAssets/BusEffectPreset.h>

// 버스 dynamics 프리셋이다(Docs/Design/AudioSystem 3.47.6절, UE
// USubmixEffectDynamicsProcessorPreset — FSubmixEffectDynamicsProcessorSettings 필드·기본값).
namespace rocks {

class MixBus;

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API BusDynamicsPreset final : public BusEffectPreset {
    ROCKS_GENERATED_BODY()

public:
    explicit BusDynamicsPreset(Allocator& allocator) noexcept : BusEffectPreset(allocator) {
        keyLowShelf.cutoffHz = audio::DefaultKeyLowShelfHz;
    }

    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Type")
    BusDynamicsType type = BusDynamicsType::Compressor;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", EnableIf = "!bypass")
    BusDynamicsPeakMode peakMode = BusDynamicsPeakMode::Peak;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", EnableIf = "!bypass")
    BusDynamicsLinkMode linkMode = BusDynamicsLinkMode::Average;
    // dB·ms·비율 값이다(UE 기본값, 범위는 audio::MinDynamicsThresholdDb 등 — 3.47.4절).
    ROCKS_PROPERTY(Edit, Category = "General", DisplayName = "Input Gain (dB)", Min = -96, Max = 96,
                   SliderMin = -12, SliderMax = 20, EnableIf = "!bypass")
    float inputGainDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", DisplayName = "Threshold (dB)", Min = -60, Max = 0,
                   EnableIf = "!bypass")
    float thresholdDb = -6.0f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", Min = 1, Max = 20,
                   EnableIf =
                       "!bypass && (type == BusDynamicsType::Compressor || type == "
                       "BusDynamicsType::Expander || type == BusDynamicsType::UpwardsCompressor)")
    float ratio = 1.5f;
    ROCKS_PROPERTY(Edit, Category = "Dynamics", DisplayName = "Knee (dB)", Min = 0, Max = 20,
                   EnableIf = "!bypass")
    float kneeBandwidthDb = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Look Ahead (ms)", Min = 0, Max = 50,
                   EnableIf = "!bypass")
    float lookAheadMs = 3.0f;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Attack Time (ms)", Min = 1,
                   Max = 300, SliderMax = 200, EnableIf = "!bypass")
    float attackMs = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Response", DisplayName = "Release Time (ms)", Min = 20,
                   Max = 5000, EnableIf = "!bypass")
    float releaseMs = 100.0f;
    // key 원천과 key 버스다(Bus면 keyBus가 있어야 한다 — 장치에 등록된 버스만 쓰인다).
    ROCKS_PROPERTY(Edit, Category = "Sidechain", EnableIf = "!bypass")
    BusDynamicsKeySource keySource = BusDynamicsKeySource::Default;
    ROCKS_PROPERTY(Edit, Category = "Sidechain", DisplayName = "External Bus",
                   ShowIf = "!bypass && keySource == BusDynamicsKeySource::Bus")
    ObjectRef<MixBus> keyBus;
    ROCKS_PROPERTY(Edit, Category = "Response", EnableIf = "!bypass") bool analogMode = true;
    ROCKS_PROPERTY(Edit, Category = "General", DisplayAfter = "type") bool bypass = false;
    ROCKS_PROPERTY(Edit, Category = "Sidechain", EnableIf = "!bypass") bool keyAudition = false;
    ROCKS_PROPERTY(Edit, Category = "Sidechain", DisplayName = "External Input Gain (dB)",
                   Min = -96, Max = 96, SliderMin = -60, SliderMax = 30,
                   EnableIf = "!bypass && keySource != BusDynamicsKeySource::Default")
    float keyGainDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Output", DisplayName = "Output Gain (dB)", Min = -96, Max = 96,
                   SliderMin = -60, SliderMax = 30, EnableIf = "!bypass")
    float outputGainDb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Sidechain", DisplayName = "Key Highshelf",
                   EnableIf = "!bypass")
    BusDynamicsShelf keyHighShelf;
    ROCKS_PROPERTY(Edit, Category = "Sidechain", DisplayName = "Key Lowshelf", EnableIf = "!bypass")
    BusDynamicsShelf keyLowShelf;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
