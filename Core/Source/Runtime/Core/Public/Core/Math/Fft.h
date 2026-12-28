#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::math {

// 임의 길이 복소 FFT다. 길이가 2의 거듭제곱이면 radix-2, 아니면 Bluestein 알고리즘이라 소수
// 길이에서도 O(N log N)이다. 배정밀도로 계산한다. 2의 거듭제곱 실수 열을 실시간으로 바꾸는 일은
// audio::RealFft가 더 빠르다.
//
// 스레드: 만든 뒤의 Forward와 Inverse는 할당하지 않지만 객체 안의 작업 버퍼를 쓴다. 객체 하나를
// 한 번에 한 스레드에서만 쓴다.
//
// 사용 예:
//   auto fft = math::Fft::TryCreate(43, allocator);
//   fft.Value().Forward(real, imaginary);   // 제자리에서 바꾼다(43칸씩)
//   fft.Value().Inverse(real, imaginary);   // 결과는 43배다
class ROCKS_CORE_API Fft final {
public:
    static constexpr uint32 MaxSize = 1u << 20;

    // 오류: size가 0이거나 MaxSize를 넘으면 InvalidArgument, 할당 실패 OutOfMemory.
    [[nodiscard]] static Result<Fft> TryCreate(uint32 size, Allocator& allocator) noexcept;

    Fft(Fft&&) noexcept = default;
    Fft& operator=(Fft&&) noexcept = default;
    Fft(const Fft&) = delete;
    Fft& operator=(const Fft&) = delete;
    ~Fft() noexcept = default;

    uint32 Size() const noexcept {
        return size_;
    }

    // X[k] = Σ x[n]·e^(−2πikn/N)를 제자리에 쓴다. 두 열의 길이는 Size()여야 한다(계약).
    void Forward(Span<double> real, Span<double> imaginary) noexcept;

    // x[n] = Σ X[k]·e^(+2πikn/N)를 제자리에 쓴다. N으로 나누지 않는다: Forward 뒤에 부르면 처음
    // 값의 N배다.
    void Inverse(Span<double> real, Span<double> imaginary) noexcept;

private:
    explicit Fft(Allocator& allocator) noexcept;

    Result<void> Prepare(uint32 size) noexcept;
    // 길이가 blockSize_인 제자리 radix-2 FFT다.
    void Radix2(double* real, double* imaginary) const noexcept;

    uint32 size_ = 0;
    // radix-2로 도는 길이다. size_가 2의 거듭제곱이면 size_와 같고, 아니면 2N − 1 이상이다.
    uint32 blockSize_ = 0;
    // blockSize_의 회전 인자(앞 절반)와 bit 역순 번호다.
    Array<double> cosine_;
    Array<double> sine_;
    Array<uint32> reversed_;
    // Bluestein의 e^(−πin²/N)(N칸), 그 켤레를 감아 늘인 열의 변환(blockSize_칸), 작업 버퍼다.
    // radix-2 길이면 모두 비어 있다.
    Array<double> chirpReal_;
    Array<double> chirpImaginary_;
    Array<double> kernelReal_;
    Array<double> kernelImaginary_;
    Array<double> workReal_;
    Array<double> workImaginary_;
};

} // namespace rocks::math
