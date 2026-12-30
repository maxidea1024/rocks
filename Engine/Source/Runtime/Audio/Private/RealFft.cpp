#include <Audio/RealFft.h>

#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace rocks::audio {

namespace {

// 2π다(회전 인자는 double로 계산한다).
constexpr double FftTwoPi = 6.283185307179586476925286766559;

bool IsRealFftSize(uint32 size) noexcept {
    return size >= MinRealFftSize && size <= MaxRealFftSize && (size & (size - 1)) == 0;
}

uint32 FftLog2(uint32 value) noexcept {
    uint32 bits = 0;
    while ((1u << bits) < value) {
        ++bits;
    }

    return bits;
}

} // namespace

RealFft::RealFft(Allocator& allocator) noexcept
    : cosine_(allocator), sine_(allocator), reversed_(allocator), splitCosine_(allocator),
      splitSine_(allocator), workReal_(allocator), workImag_(allocator) {
}

Result<RealFft> RealFft::TryCreate(uint32 size, Allocator& allocator) noexcept {
    if (!IsRealFftSize(size)) {
        return Result<RealFft>::Failure(ErrorCode::InvalidArgument);
    }

    RealFft fft(allocator);
    fft.size_ = size;
    fft.half_ = size / 2;
    const uint32 half = fft.half_;
    const uint32 quarter = half / 2;
    if (!fft.cosine_.TryResize(quarter) || !fft.sine_.TryResize(quarter) ||
        !fft.reversed_.TryResize(half) || !fft.splitCosine_.TryResize(half) ||
        !fft.splitSine_.TryResize(half) || !fft.workReal_.TryResize(half) ||
        !fft.workImag_.TryResize(half)) {
        return Result<RealFft>::Failure(ErrorCode::OutOfMemory);
    }

    // half 복소 FFT 회전 인자 e^(−2πik/half)의 cos·sin(k < half/2)이다.
    for (uint32 index = 0; index < quarter; ++index) {
        const double angle = FftTwoPi * static_cast<double>(index) / static_cast<double>(half);
        fft.cosine_[index] = static_cast<float>(platform::PlatformMath::Cos(angle));
        fft.sine_[index] = static_cast<float>(platform::PlatformMath::Sin(angle));
    }

    // 분리 회전 인자 W^k = e^(−2πik/N)의 cos·sin이다.
    for (uint32 index = 0; index < half; ++index) {
        const double angle = FftTwoPi * static_cast<double>(index) / static_cast<double>(size);
        fft.splitCosine_[index] = static_cast<float>(platform::PlatformMath::Cos(angle));
        fft.splitSine_[index] = static_cast<float>(platform::PlatformMath::Sin(angle));
    }

    const uint32 bits = FftLog2(half);
    for (uint32 index = 0; index < half; ++index) {
        uint32 reversed = 0;
        for (uint32 bit = 0; bit < bits; ++bit) {
            reversed |= ((index >> bit) & 1u) << (bits - 1 - bit);
        }

        fft.reversed_[index] = reversed;
    }

    return Result<RealFft>::Success(Move(fft));
}

void RealFft::Transform(bool inverse) noexcept {
    // 입력은 bit 역순으로 놓여 있다. 반복 radix-2 butterfly다.
    float* re = workReal_.Data();
    float* im = workImag_.Data();
    const uint32 count = half_;
    for (uint32 length = 2; length <= count; length <<= 1) {
        const uint32 span = length / 2;
        const uint32 step = count / length;
        for (uint32 start = 0; start < count; start += length) {
            for (uint32 offset = 0; offset < span; ++offset) {
                const float wr = cosine_[offset * step];
                const float wi = inverse ? sine_[offset * step] : -sine_[offset * step];
                const uint32 top = start + offset;
                const uint32 bottom = top + span;
                const float vr = re[bottom] * wr - im[bottom] * wi;
                const float vi = re[bottom] * wi + im[bottom] * wr;
                re[bottom] = re[top] - vr;
                im[bottom] = im[top] - vi;
                re[top] += vr;
                im[top] += vi;
            }
        }
    }
}

void RealFft::Forward(const float* input, float* real, float* imag) noexcept {
    // z[n] = x[2n] + i·x[2n+1]의 half 복소 FFT Z.
    const uint32 half = half_;
    for (uint32 index = 0; index < half; ++index) {
        const uint32 target = reversed_[index];
        workReal_[target] = input[2 * index];
        workImag_[target] = input[2 * index + 1];
    }

    Transform(false);
    const float* zr = workReal_.Data();
    const float* zi = workImag_.Data();
    // X[0] = Re Z0 + Im Z0, X[N/2] = Re Z0 − Im Z0.
    real[0] = zr[0] + zi[0];
    imag[0] = 0.0f;
    real[half] = zr[0] - zi[0];
    imag[half] = 0.0f;
    // X[k] = Xe + W^k·Xo, Xe = (Z[k] + conj Z[h−k]) / 2, Xo = −i(Z[k] − conj Z[h−k]) / 2.
    for (uint32 bin = 1; bin < half; ++bin) {
        const float ar = zr[bin];
        const float ai = zi[bin];
        const float br = zr[half - bin];
        const float bi = -zi[half - bin];
        const float evenReal = 0.5f * (ar + br);
        const float evenImag = 0.5f * (ai + bi);
        // −i·(a − b)/2 = ((ai − bi)/2, −(ar − br)/2).
        const float oddReal = 0.5f * (ai - bi);
        const float oddImag = -0.5f * (ar - br);
        const float wr = splitCosine_[bin];
        const float wi = -splitSine_[bin];
        real[bin] = evenReal + (oddReal * wr - oddImag * wi);
        imag[bin] = evenImag + (oddReal * wi + oddImag * wr);
    }
}

void RealFft::Inverse(const float* real, const float* imag, float* output) noexcept {
    // Z[k] = Xe + i·Xo, Xe = X[k] + conj X[h−k], Xo = (X[k] − conj X[h−k])·W^(−k). bin 0·h의
    // 허수부는 0으로 본다.
    const uint32 half = half_;
    for (uint32 bin = 0; bin < half; ++bin) {
        const float ar = real[bin];
        const float ai = bin == 0 ? 0.0f : imag[bin];
        const float br = real[half - bin];
        const float bi = bin == 0 ? 0.0f : -imag[half - bin];
        const float evenReal = ar + br;
        const float evenImag = ai + bi;
        const float dr = ar - br;
        const float di = ai - bi;
        const float wr = splitCosine_[bin];
        const float wi = splitSine_[bin];
        const float oddReal = dr * wr - di * wi;
        const float oddImag = dr * wi + di * wr;
        const uint32 target = reversed_[bin];
        // i·Xo = (−oddImag, or).
        workReal_[target] = evenReal - oddImag;
        workImag_[target] = evenImag + oddReal;
    }

    Transform(true);
    for (uint32 index = 0; index < half; ++index) {
        output[2 * index] = workReal_[index];
        output[2 * index + 1] = workImag_[index];
    }
}

} // namespace rocks::audio
