#pragma once

#include <Base/Types.h>

// UE 5.8 FRandomStream과 같은 수열을 내는 32 bit LCG다(Docs/Design/RenderBase 11.5절 4항,
// Renderer 28.8절). UE가 만든 표·표본(내장 noise 텍스처, 먼 하늘빛 LUT 표본 방향)을 UE와 같게
// 재현하는 데에만 쓴다. 범용 난수는 Core RandomStream(PCG — 다른 수열)이다.
//
// 사용 예(UE FRandomStream(0xDE4DC0DE).GetFraction() 두 번과 같다):
//   render::LcgFractionStream stream(0xDE4DC0DEu);
//   const float u0 = stream.NextFraction();
//   const float u1 = stream.NextFraction();
//
// 셰이더(Sky/SkyAtmosphereLuts.rsf)가 같은 상수로 같은 수열을 만든다.
namespace rocks::render {

// LCG 곱수·더함수(UE FRandomStream::MutateSeed)와 분수 변환(상태 상위 23 bit → 2^-23 간격)이다.
inline constexpr uint32 LcgFractionMultiplier = 196314165u;
inline constexpr uint32 LcgFractionIncrement = 907633515u;
inline constexpr uint32 LcgFractionShift = 9;
inline constexpr float LcgFractionScale = 1.0f / 8388608.0f;

class LcgFractionStream {
public:
    explicit constexpr LcgFractionStream(uint32 seed) noexcept : seed_(seed) {
    }

    // 상태를 한 번 진행하고 [0, 1) 분수를 돌려준다(UE GetFraction — float 정확: 23 bit 정수와
    // 2의 거듭제곱 곱).
    constexpr float NextFraction() noexcept {
        seed_ = seed_ * LcgFractionMultiplier + LcgFractionIncrement;
        return static_cast<float>(seed_ >> LcgFractionShift) * LcgFractionScale;
    }

    // 지금 상태다.
    constexpr uint32 State() const noexcept {
        return seed_;
    }

private:
    uint32 seed_;
};

} // namespace rocks::render
