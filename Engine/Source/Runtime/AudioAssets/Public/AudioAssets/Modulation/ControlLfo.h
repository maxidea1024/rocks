#pragma once

#include <AudioAssets/Modulation/ControlGenerator.h>
#include <Meta/Annotations.h>

// LFO 생성기다(Docs/Design/AudioSystem 3.53.2·3.53.3절, UE USoundModulationGeneratorLFO —
// SoundModulationLFO.h). 단극이고 값 = 모양 × amplitude + offset이다.
namespace rocks {

// LFO 모양이다(UE ESoundModulationLFOShape — audio::ControlLfoShape와 같은 순서).
ROCKS_ENUM()
enum class LfoShape : uint8 {
    Sine = 0,
    UpSaw = 1,
    DownSaw = 2,
    Square = 3,
    Triangle = 4,
    Exponential = 5,
    RandomSampleHold = 6
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ControlLfo final : public ControlGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit ControlLfo(Allocator& allocator) noexcept : ControlGenerator(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Modulation", EnableIf = "!bypass")
    LfoShape shape = LfoShape::Sine;
    // Exponential 지수다(≥ 1e−8).
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0.000001, SliderMin = 0.25, SliderMax = 10,
                   ShowIf = "!bypass && shape == LfoShape::Exponential")
    float exponentialFactor = 3.5f;
    // Square 폭이다([0, 1] — 계산은 [0.02, 0.98]로 자른다).
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Max = 1,
                   ShowIf = "!bypass && shape == LfoShape::Square")
    float width = 0.5f;
    // [0, 1]이다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Max = 1, EnableIf = "!bypass")
    float amplitude = 1.0f;
    // [0, 20] Hz다(0이면 첫 값 1을 유지한다).
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Max = 20, Units = "Hertz",
                   EnableIf = "!bypass")
    float frequency = 1.0f;
    // [0, 1]이다(자르지 않고 더한다).
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, Max = 1, EnableIf = "!bypass")
    float offset = 0.0f;
    // 위상 offset이다(≥ 0, 1로 나눈 나머지를 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Modulation", Min = 0, SliderMax = 1, EnableIf = "!bypass")
    float phase = 0.0f;
    // 거짓이면 한 주기 뒤 마지막 값을 유지한다.
    ROCKS_PROPERTY(Edit, Category = "Modulation", EnableIf = "!bypass") bool looping = true;

    // 엔진이 쓰는 설정 값이다(bypass 제외). 검사하지 않는다(audio::ValidateControlLfo).
    audio::ControlLfoSettings Values() const noexcept;

protected:
    Result<void> FillModulator(ControlModulatorData& out, Allocator& allocator,
                               ObjectRegistry& registry,
                               const ObjectAccessContext& access) const noexcept override;
};

} // namespace rocks
