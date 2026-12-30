#pragma once

#include <AudioAssets/Modulation/ControlGenerator.h>

// AD 엔벨로프 생성기다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE
// USoundModulationGeneratorADEnvelope — attack 곡선을 실제로 쓴다, 07장).
namespace rocks {

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlAdEnvelope final : public ControlGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlAdEnvelope(Allocator& allocator) noexcept : ControlGenerator(allocator) {
    }

    // 초(≥ 0 — looping이면 합 > 0)다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Units = "Seconds", EnableIf = "!bypass")
    float attackTime = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Units = "Seconds", EnableIf = "!bypass")
    float decayTime = 1.0f;
    // 곡선 지수(> 0)다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, ExclusiveMin, EnableIf = "!bypass")
    float attackCurve = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, ExclusiveMin, EnableIf = "!bypass")
    float decayCurve = 1.0f;
    // 거짓이면 끝난 뒤 0을 유지한다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", EnableIf = "!bypass") bool looping = true;

    // 엔진이 쓰는 설정 값이다(bypass 제외). 검사하지 않는다(audio::ValidateControlAd).
    audio::ControlAdSettings Values() const noexcept;

protected:
    Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                               ObjectRegistry& registry,
                               const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
