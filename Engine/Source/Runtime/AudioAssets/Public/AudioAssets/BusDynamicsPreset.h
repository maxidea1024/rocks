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

    ROCKS_PROPERTY() BusDynamicsType type = BusDynamicsType::Compressor;
    ROCKS_PROPERTY() BusDynamicsPeakMode peakMode = BusDynamicsPeakMode::Peak;
    ROCKS_PROPERTY() BusDynamicsLinkMode linkMode = BusDynamicsLinkMode::Average;
    // dB·ms·비율 값이다(UE 기본값, 범위는 audio::MinDynamicsThresholdDb 등 — 3.47.4절).
    ROCKS_PROPERTY() float inputGainDb = 0.0f;
    ROCKS_PROPERTY() float thresholdDb = -6.0f;
    ROCKS_PROPERTY() float ratio = 1.5f;
    ROCKS_PROPERTY() float kneeBandwidthDb = 10.0f;
    ROCKS_PROPERTY() float lookAheadMs = 3.0f;
    ROCKS_PROPERTY() float attackMs = 10.0f;
    ROCKS_PROPERTY() float releaseMs = 100.0f;
    // key 원천과 key 버스다(Bus면 keyBus가 있어야 한다 — 장치에 등록된 버스만 쓰인다).
    ROCKS_PROPERTY() BusDynamicsKeySource keySource = BusDynamicsKeySource::Default;
    ROCKS_PROPERTY() ObjectRef<MixBus> keyBus;
    ROCKS_PROPERTY() bool analogMode = true;
    ROCKS_PROPERTY() bool bypass = false;
    ROCKS_PROPERTY() bool keyAudition = false;
    ROCKS_PROPERTY() float keyGainDb = 0.0f;
    ROCKS_PROPERTY() float outputGainDb = 0.0f;
    ROCKS_PROPERTY() BusDynamicsShelf keyHighShelf;
    ROCKS_PROPERTY() BusDynamicsShelf keyLowShelf;

    Result<void> MakeEffectValue(BusEffectValue& out, ObjectRegistry& registry,
                                 const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
