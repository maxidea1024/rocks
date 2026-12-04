#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 실수 입력 FFT다(Docs/Design/AudioSystem 3.56.3절 — UE FFTAlgorithm 대응, 자체 구현). 크기 N의
// 실수 열을 N/2 + 1개 복소 bin으로 바꾸고 되돌린다. N/2 복소 FFT(스칼라 radix-2) 뒤 짝·홀 분리로
// 실수 변환을 만든다. 회전 인자는 생성 때 double sin·cos로 만들어 float로 둔다(같은 플랫폼에서
// 결정적).
//
// 스레드: 생성(할당)은 제어 쪽, Forward·Inverse는 무할당이지만 객체 안 작업 버퍼를 쓰므로 한
// 스레드에서만 부른다.
//
// 사용 예:
//   auto fft = RealFft::TryCreate(512, allocator);
//   fft.Value().Forward(samples, real, imag);       // real·imag는 257칸
//   fft.Value().Inverse(real, imag, samples);       // 결과는 N배 — 1/N을 곱한다
namespace rocks::audio {

inline constexpr uint32 MinRealFftSize = 64;
inline constexpr uint32 MaxRealFftSize = 8192;

class ROCKS_AUDIO_API RealFft {
public:
    // size가 [MinRealFftSize, MaxRealFftSize]의 2의 거듭제곱이 아니면 InvalidArgument, 할당 실패는
    // OutOfMemory다.
    [[nodiscard]] static Result<RealFft> TryCreate(uint32 size, Allocator& allocator) noexcept;

    RealFft(RealFft&&) noexcept = default;
    RealFft& operator=(RealFft&&) noexcept = default;
    RealFft(const RealFft&) = delete;
    RealFft& operator=(const RealFft&) = delete;
    ~RealFft() noexcept = default;

    uint32 Size() const noexcept {
        return size_;
    }

    // 복소 bin 수(N/2 + 1)다. bin 0은 직류, bin N/2는 Nyquist다(두 bin의 허수부는 0).
    uint32 BinCount() const noexcept {
        return size_ / 2 + 1;
    }

    // input(N개)의 DFT X[k] = Σ x[n]·e^(−2πikn/N)를 real·imag(각 BinCount개)에 쓴다. 배율 없음.
    void Forward(const float* input, float* real, float* imag) noexcept;

    // bin(각 BinCount개 — bin 0·N/2의 허수부는 무시)을 실수 열로 되돌려 output(N개)에 쓴다. 결과는
    // N·x다(Inverse(Forward(x)) = N·x — 1/N은 호출자가 곱한다).
    void Inverse(const float* real, const float* imag, float* output) noexcept;

private:
    explicit RealFft(Allocator& allocator) noexcept;

    // 작업 버퍼(half 칸)의 복소 FFT다(inverse면 e^(+i)).
    void Transform(bool inverse) noexcept;

    uint32 size_ = 0;
    uint32 half_ = 0;
    // half 복소 FFT의 회전 인자(cos·sin, half/2칸)·bit 역순 표, 분리 회전 인자 W^k(cos·sin,
    // half칸), 작업 버퍼(re·im, half칸)다.
    Array<float> cosine_;
    Array<float> sine_;
    Array<uint32> reversed_;
    Array<float> splitCosine_;
    Array<float> splitSine_;
    Array<float> workReal_;
    Array<float> workImag_;
};

} // namespace rocks::audio
