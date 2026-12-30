#pragma once

#include <Audio/WaveTable.h>

// WaveTable sampler다(Docs/Design/AudioSystem 3.57.47절 f10a — UE 5.8 FWaveTableSampler 대응).
// 표를 블록마다 freq 주기만큼 돌며 읽는다. 표본 i의 누적 색인은 a[i] = last + step·i(step =
// freq·N / 블록 길이, N = 표 표본 수)이고, 읽는 색인은 a[i] + frac(phase + phaseMod[i])·N이다.
// 색인은 N으로 감아(음수 포함) 보간한다. UE와 다른 점(07장 — 결함 고침):
// - sync가 있는 블록 끝 색인은 step·(블록 길이 − 마지막 sync frame)이다(UE는 위상이 튄다).
// - Cubic은 정규화 값의 Catmull-Rom이다(UE는 비트 깊이마다 접선이 다르다).
// - 음수 색인은 floor 나머지로 감는다(UE `%`는 음수 색인을 읽는다).
// - one-shot 끝은 누적 색인(phase 제외)으로 판정하고, 끝 표본부터 출력은 0이다.
// UE MaxValue 보간·freqMod 인자는 노드가 쓰지 않아 두지 않는다.
//
// 사용 예:
//   WaveTableSampler sampler;
//   sampler.settings.freq = 440.0f / blockRate;     // 블록마다 도는 주기 수
//   sampler.settings.interpolation = WaveTableInterpolation::Cubic;
//   (void)sampler.Process(table.View(), {}, {}, Span<float>(out, frames));
namespace rocks::audio {

// 보간 방식이다(UE EInterpolationMode None·Linear·Cubic — MaxValue 제외).
enum class WaveTableInterpolation : uint8 {
    None,
    Linear,
    Cubic
};

inline constexpr uint32 WaveTableInterpolationCount = 3;

// 단일 표본 읽기의 표 끝 동작이다(UE ESingleSampleMode — Zero 0, Unit 1, Hold finalValue, Loop
// 감음).
enum class WaveTableSingleSampleMode : uint8 {
    Zero,
    Unit,
    Hold,
    Loop
};

inline constexpr uint32 WaveTableSingleSampleModeCount = 4;

// sampler 설정이다(UE FWaveTableSampler::FSettings 기본값).
struct WaveTableSamplerSettings {
    // 출력 = 표 값·amplitude + offset이다(one-shot이 끝난 표본·빈 표는 0).
    float amplitude = 1.0f;
    float offset = 0.0f;
    // 블록마다 도는 표 주기 수다(음수면 거꾸로 읽는다).
    float freq = 1.0f;
    // 표 길이 비율의 위상이다(소수부만 쓴다).
    float phase = 0.0f;
    WaveTableInterpolation interpolation = WaveTableInterpolation::Linear;
    // 참이면 누적 색인의 절댓값이 N에 닿는 표본에서 끝나고 그 뒤는 0이다.
    bool oneShot = false;
};

class ROCKS_AUDIO_API WaveTableSampler {
public:
    // 블록 하나를 읽어 out에 쓴다. phaseMod·sync는 비거나 out과 같은 길이여야 한다(아니면 계약
    // 위반 assert). sync[i] ≠ 0이면 그 표본에서 누적 색인을 0부터 다시 센다(끝난 one-shot은 다시
    // 시작하지 않는다 — Reset만 다시 시작한다). 돌려주는 값은 이 블록에서 one-shot이 끝난
    // 표본(그 표본부터 0), 끝나지 않았거나 이미 끝나 있었으면 −1이다. 빈 표는 0을 쓰고 −1이다.
    // oneShot이 거짓이면 끝 표지를 지우고 낸다. freq·phase·누적 색인이 유한하지 않으면 무음이고
    // 누적 색인은 0, one-shot은 첫 표본에서 끝난다. phaseMod 표본이 유한하지 않으면 그 표본은
    // 표 값 0으로 읽는다(출력은 0·amplitude + offset = offset).
    int32 Process(const WaveTableView& table, Span<const float> phaseMod, Span<const float> sync,
                  Span<float> out) noexcept;

    // 단일 표본을 읽는다(UE FinalizeSingleSample — 상태를 바꾸지 않는다, freq·누적 색인은 쓰지
    // 않는다 — UE 노드의 freq 0·블록마다 Reset과 같다). 색인 = frac(phase)·N.
    // Loop가 아니면 색인 > N − 1은 [마지막 표본, mode 값] 두 표본 표를 같은 보간으로
    // frac(색인)에서 읽고, phase > 0이고 frac(phase) = 0이면 mode 값이다. 빈 표는 0이다.
    float ProcessSingle(const WaveTableView& table, WaveTableSingleSampleMode mode) const noexcept;

    // 누적 색인과 one-shot 끝 표지를 지운다.
    void Reset() noexcept;

    // one-shot이 끝났는지다(Reset까지 유지).
    bool Finished() const noexcept {
        return finished_;
    }

    // 다음 블록 첫 표본의 누적 색인이다(one-shot이 아니면 [0, N)).
    double LastIndex() const noexcept {
        return last_;
    }

    WaveTableSamplerSettings settings;

private:
    double last_ = 0.0;
    bool finished_ = false;
};

// 색인 index(표본 단위, 음수 가능 — N으로 감는다)의 보간 값이다. 빈 표·유한하지 않은 색인은
// 0이다.
ROCKS_AUDIO_API float SampleWaveTable(const WaveTableView& table, double index,
                                      WaveTableInterpolation interpolation) noexcept;

} // namespace rocks::audio
