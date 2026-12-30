// 임의 길이 복소 FFT(Docs/Design/Terrain 8.9.2절).
#include <Core/Math/Fft.h>

#include <Core/Assert.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::math {

namespace {

bool FftIsPowerOfTwo(uint32 value) noexcept {
    return (value & (value - 1)) == 0;
}

} // namespace

Fft::Fft(Allocator& allocator) noexcept
    : cosine_(allocator), sine_(allocator), reversed_(allocator), chirpReal_(allocator),
      chirpImaginary_(allocator), kernelReal_(allocator), kernelImaginary_(allocator),
      workReal_(allocator), workImaginary_(allocator) {
}

Result<Fft> Fft::TryCreate(uint32 size, Allocator& allocator) noexcept {
    if (size == 0 || size > MaxSize) {
        return Result<Fft>::Failure(ErrorCode::InvalidArgument);
    }

    Fft fft(allocator);
    if (auto prepared = fft.Prepare(size); !prepared) {
        return Result<Fft>::Failure(prepared.Error());
    }

    return Result<Fft>::Success(Move(fft));
}

Result<void> Fft::Prepare(uint32 size) noexcept {
    size_ = size;
    const bool isRadix2 = FftIsPowerOfTwo(size);
    blockSize_ = 1;
    uint32 bits = 0;
    while (blockSize_ < (isRadix2 ? size : 2 * size - 1)) {
        blockSize_ *= 2;
        ++bits;
    }

    const usize half = blockSize_ / 2;
    if (!cosine_.TryResize(half) || !sine_.TryResize(half) || !reversed_.TryResize(blockSize_)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < half; ++index) {
        const double angle =
            TwoPi<double> * static_cast<double>(index) / static_cast<double>(blockSize_);
        cosine_[index] = Cos(angle);
        sine_[index] = Sin(angle);
    }

    for (uint32 index = 0; index < blockSize_; ++index) {
        uint32 reversed = 0;
        for (uint32 bit = 0; bit < bits; ++bit) {
            reversed |= ((index >> bit) & 1u) << (bits - 1 - bit);
        }

        reversed_[index] = reversed;
    }

    if (isRadix2) {
        return Result<void>::Success();
    }

    if (!chirpReal_.TryResize(size) || !chirpImaginary_.TryResize(size) ||
        !kernelReal_.TryResize(blockSize_) || !kernelImaginary_.TryResize(blockSize_) ||
        !workReal_.TryResize(blockSize_) || !workImaginary_.TryResize(blockSize_)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < blockSize_; ++index) {
        kernelReal_[index] = 0.0;
        kernelImaginary_[index] = 0.0;
    }

    // n²을 2N으로 나눈 나머지로 각을 만든다. n이 커도 정밀도가 떨어지지 않는다.
    const uint64 period = 2ull * size;
    for (usize index = 0; index < size; ++index) {
        const uint64 square = static_cast<uint64>(index) * index % period;
        const double angle = Pi<double> * static_cast<double>(square) / static_cast<double>(size);
        chirpReal_[index] = Cos(angle);
        chirpImaginary_[index] = -Sin(angle);
        const usize mirrored = index == 0 ? 0 : blockSize_ - index;
        kernelReal_[index] = chirpReal_[index];
        kernelImaginary_[index] = -chirpImaginary_[index];
        kernelReal_[mirrored] = chirpReal_[index];
        kernelImaginary_[mirrored] = -chirpImaginary_[index];
    }

    Radix2(kernelReal_.Data(), kernelImaginary_.Data());
    return Result<void>::Success();
}

void Fft::Radix2(double* real, double* imaginary) const noexcept {
    const uint32 count = blockSize_;
    for (uint32 index = 0; index < count; ++index) {
        const uint32 target = reversed_[index];
        if (index < target) {
            const double swappedReal = real[index];
            const double swappedImaginary = imaginary[index];
            real[index] = real[target];
            imaginary[index] = imaginary[target];
            real[target] = swappedReal;
            imaginary[target] = swappedImaginary;
        }
    }

    for (uint32 length = 2; length <= count; length *= 2) {
        const uint32 half = length / 2;
        const uint32 step = count / length;
        for (uint32 start = 0; start < count; start += length) {
            for (uint32 offset = 0; offset < half; ++offset) {
                const double turnReal = cosine_[offset * step];
                const double turnImaginary = -sine_[offset * step];
                const uint32 top = start + offset;
                const uint32 bottom = top + half;
                const double movedReal =
                    real[bottom] * turnReal - imaginary[bottom] * turnImaginary;
                const double movedImaginary =
                    real[bottom] * turnImaginary + imaginary[bottom] * turnReal;
                real[bottom] = real[top] - movedReal;
                imaginary[bottom] = imaginary[top] - movedImaginary;
                real[top] += movedReal;
                imaginary[top] += movedImaginary;
            }
        }
    }
}

void Fft::Forward(Span<double> real, Span<double> imaginary) noexcept {
    ROCKS_ASSERT(real.Size() == size_ && imaginary.Size() == size_);
    if (chirpReal_.IsEmpty()) {
        Radix2(real.Data(), imaginary.Data());
        return;
    }

    // Bluestein: kn = (k² + n² − (k − n)²) / 2라서 DFT가 chirp와의 합성곱이 된다.
    for (usize index = 0; index < size_; ++index) {
        workReal_[index] =
            real[index] * chirpReal_[index] - imaginary[index] * chirpImaginary_[index];
        workImaginary_[index] =
            real[index] * chirpImaginary_[index] + imaginary[index] * chirpReal_[index];
    }

    for (usize index = size_; index < blockSize_; ++index) {
        workReal_[index] = 0.0;
        workImaginary_[index] = 0.0;
    }

    Radix2(workReal_.Data(), workImaginary_.Data());
    for (usize index = 0; index < blockSize_; ++index) {
        const double valueReal = workReal_[index];
        const double valueImaginary = workImaginary_[index];
        workReal_[index] =
            valueReal * kernelReal_[index] - valueImaginary * kernelImaginary_[index];
        workImaginary_[index] =
            valueReal * kernelImaginary_[index] + valueImaginary * kernelReal_[index];
    }

    // 실수부와 허수부를 바꿔 부르면 되돌리는 변환이다.
    Radix2(workImaginary_.Data(), workReal_.Data());
    const double scale = 1.0 / static_cast<double>(blockSize_);
    for (usize index = 0; index < size_; ++index) {
        const double valueReal = workReal_[index] * scale;
        const double valueImaginary = workImaginary_[index] * scale;
        real[index] = valueReal * chirpReal_[index] - valueImaginary * chirpImaginary_[index];
        imaginary[index] = valueReal * chirpImaginary_[index] + valueImaginary * chirpReal_[index];
    }
}

void Fft::Inverse(Span<double> real, Span<double> imaginary) noexcept {
    Forward(imaginary, real);
}

} // namespace rocks::math
