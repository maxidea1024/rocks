#pragma once

#include <Base/Types.h>
#include <Core/Math/RandomStream.h>

// 잡음 DSP다(Docs/Design/AudioSystem 3.57.37절 — UE SignalProcessing Noise·PerlinNoise와 Core
// FMath::PerlinNoise1D의 식). SoundGraph Noise·Perlin 노드가 쓰고 그래프 밖 DSP도 쓸 수 있다.
//
// - WhiteNoise: 난수 [−1, 1)(UE FWhiteNoise — FRand × 2 − 1).
// - PinkNoise: white를 CCRMA 1/f IIR(4 FF·3 FB)로 거른다(UE FPinkNoise — 정규화하지 않아 white보다
//   약 21 dB 작다).
// - PerlinNoise1D: UE 순열 256·기울기 ±k/8·5차 fade, 결과 (−1, 1). PerlinLayers는 층 평균.
//
// 사용 예:
//   PinkNoise pink(seed, stream);
//   for (float& sample : block) { sample = pink.Next(); }
//
// 스레드: 객체 하나는 한 스레드가 쓴다. 할당하지 않는다.
namespace rocks::audio {

class WhiteNoise {
public:
    explicit WhiteNoise(uint64 seed, uint64 stream = RandomStream::DefaultStream) noexcept
        : random_(seed, stream) {
    }

    float Next() noexcept {
        return random_.NextFloat01() * 2.0f - 1.0f;
    }

private:
    RandomStream random_;
};

class ROCKS_AUDIO_API PinkNoise {
public:
    explicit PinkNoise(uint64 seed, uint64 stream = RandomStream::DefaultStream) noexcept
        : white_(seed, stream) {
    }

    float Next() noexcept;

private:
    WhiteNoise white_;
    // 앞 입력 셋과 앞 출력 셋이다.
    float inputs_[3] = {};
    float outputs_[3] = {};
};

// 1D Perlin 잡음이다(UE FMath::PerlinNoise1D — 주기 256, (−1, 1)).
ROCKS_AUDIO_API float PerlinNoise1D(float x) noexcept;

// 층 n(1–8)의 Perlin 평균이다(UE PerlinValueNoise1D — Σ noise(x·2^k)/2^k ÷ Σ 2^−k).
ROCKS_AUDIO_API float PerlinLayers(float x, uint32 layers) noexcept;

// PerlinLayers 층 상한이다(UE MaxOctaves).
inline constexpr uint32 MaxPerlinLayers = 8;

} // namespace rocks::audio
