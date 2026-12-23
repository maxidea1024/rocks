#pragma once

#include <Audio/RealFft.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::editor {

inline constexpr uint32 SpectrumBandCount = 128;
inline constexpr float SpectrumMinHz = 20.0f;
inline constexpr float SpectrumMaxHz = 20000.0f;
inline constexpr float SpectrumReleaseMs = 300.0f;

// 최근 소리의 주파수별 크기다(Docs/Design/AudioSystem 3.60c.6절 — UE SAudioSpectrumPlot과
// USynesthesiaSpectrumAnalyzer). 로그 간격 띠마다 가장 큰 bin의 진폭이고, 채널이 여럿이면 가장 큰
// 채널의 것이다. 진폭 1인 사인파는 약 1(0 dB)이다. 바로 오르고 SpectrumReleaseMs의 시정수로
// 내려온다. 한 스레드에서만 쓴다.
//
// 사용 예:
//   (void)spectrum.Reset(2, 48000);
//   spectrum.Process(channels, frames);
//   const Span<const float> bands = spectrum.Bands();
class SoundSpectrum final {
public:
    explicit SoundSpectrum(Allocator& allocator) noexcept;

    // 무음에서 다시 시작한다. 오류: 할당 실패(이때 Bands가 비었다).
    Result<void> Reset(uint32 channels, uint32 sampleRate) noexcept;
    // 채널과 표본율은 두고 무음에서 다시 시작한다.
    void Restart() noexcept;
    // 띠가 없는 상태로 돌아간다.
    void Clear() noexcept;
    // samples는 Reset에 준 채널 수만큼이다.
    void Process(const float* const* samples, uint32 frames) noexcept;

    // 낮은 주파수부터 띠마다의 진폭이다.
    Span<const float> Bands() const noexcept {
        return bands_.View();
    }

    // 띠 가운데의 주파수다.
    float BandHz(uint32 band) const noexcept;
    // 가장 높은 띠의 위 끝이다(SpectrumMaxHz와 표본율의 절반 가운데 작은 쪽).
    float TopHz() const noexcept {
        return topHz_;
    }

private:
    float EdgeHz(float band) const noexcept;
    // 링의 최근 소리를 분석하고 elapsed frame만큼 내려온 앞 값과 큰 쪽을 남긴다.
    void Analyze(uint32 elapsed) noexcept;
    // power_에서 [low, high] Hz의 가장 큰 전력이다.
    float BandPower(float lowHz, float highHz) const noexcept;

    Allocator& allocator_;
    Optional<audio::RealFft> fft_;
    uint32 channels_ = 0;
    uint32 sampleRate_ = 0;
    float topHz_ = SpectrumMaxHz;
    // 채널마다 FFT 하나 길이의 링이다.
    Array<float> history_;
    uint32 oldest_ = 0;
    // 마지막 분석 뒤 온 frame 수다.
    uint32 pending_ = 0;
    Array<float> window_;
    Array<float> input_;
    Array<float> real_;
    Array<float> imaginary_;
    // bin마다 채널 가운데 가장 큰 전력이다.
    Array<float> power_;
    Array<float> bands_;
};

} // namespace rocks::editor
