#pragma once

#include <AudioAssets/Modulation/ControlGenerator.h>
#include <Object/ObjectRefs.h>

// 신호 버스 envelope follower 생성기다(Docs/Design/AudioSystem 3.54.2·3.54.4절, UE
// USoundModulationGeneratorEnvelopeFollower — SoundModulationEnvelopeFollower.h:26–53). 버스 신호의
// peak envelope(채널 최댓값, [0, 1])이고 invert면 1 − 값이다. 버스가 없으면 0(invert면 1)이다.
namespace rocks {

class SignalBus;

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlEnvelopeFollower final : public ControlGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlEnvelopeFollower(Allocator& allocator) noexcept : ControlGenerator(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Modulation", EnableIf = "!bypass")
    ObjectRef<SignalBus> signalBus;
    // 입력 이득(≥ 0)이다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, EnableIf = "!bypass") float gain = 1.0f;
    // 초(> 0 — UE 기본 0.010·0.100)다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, ExclusiveMin, Units = "Seconds",
                   EnableIf = "!bypass")
    float attackTime = 0.010f;
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, ExclusiveMin, Units = "Seconds",
                   EnableIf = "!bypass")
    float releaseTime = 0.100f;
    ROCKS_PROPERTY(Edit, Category = "Modulation", EnableIf = "!bypass") bool invert = false;

protected:
    Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                               ObjectRegistry& registry,
                               const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
