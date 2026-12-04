#include <Audio/RealFft.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// AU10e1 실수 FFT 시험이다(Docs/Design/AudioSystem 3.56.3·3.56.7절): 크기별 왕복, 직접 DFT와 비교,
// 임펄스 → 평탄, 정현파 → 한 bin, 크기 밖 거부.
using namespace rocks;
namespace real_fft_tests_file {

using namespace rocks::audio;

namespace {

constexpr double FftTestTwoPi = 6.283185307179586476925286766559;

Array<float> MakeFloats(Allocator& allocator, uint32 count) noexcept {
    Array<float> values(allocator);
    if (!values.TryResize(count)) {
        platform::Fatal("Real FFT test buffer was not allocated");
    }

    return values;
}

RealFft MakeFft(uint32 size, Allocator& allocator) noexcept {
    auto made = RealFft::TryCreate(size, allocator);
    if (!made) {
        platform::Fatal("Real FFT test size was rejected");
    }

    return Move(made.Value());
}

} // namespace

// 왕복: 모든 허용 크기에서 Inverse(Forward(x)) / N이 x와 같다(float 오차 안).
TEST(Audio_RealFftRoundTrip) {
    SystemAllocator allocator;
    RandomStream random(7);
    for (uint32 size = MinRealFftSize; size <= MaxRealFftSize; size <<= 1) {
        RealFft fft = MakeFft(size, allocator);
        Array<float> input = MakeFloats(allocator, size);
        Array<float> output = MakeFloats(allocator, size);
        Array<float> real = MakeFloats(allocator, fft.BinCount());
        Array<float> imag = MakeFloats(allocator, fft.BinCount());
        for (float& value : input) {
            value = random.NextFloatInRange(-1.0f, 1.0f);
        }

        fft.Forward(input.Data(), real.Data(), imag.Data());
        fft.Inverse(real.Data(), imag.Data(), output.Data());
        float worst = 0.0f;
        const float scale = 1.0f / static_cast<float>(size);
        for (uint32 index = 0; index < size; ++index) {
            worst = math::Max(worst, math::Abs(output[index] * scale - input[index]));
        }

        CHECK(worst < 1.0e-5f);
    }
}

// 직접 DFT와 비교한다(N = 64·256, 무작위 입력 — 오차는 bin 크기에 비례).
TEST(Audio_RealFftMatchesDirectDft) {
    SystemAllocator allocator;
    RandomStream random(11);
    const uint32 sizes[] = {64, 256};
    for (const uint32 size : sizes) {
        RealFft fft = MakeFft(size, allocator);
        Array<float> input = MakeFloats(allocator, size);
        Array<float> real = MakeFloats(allocator, fft.BinCount());
        Array<float> imag = MakeFloats(allocator, fft.BinCount());
        for (float& value : input) {
            value = random.NextFloatInRange(-1.0f, 1.0f);
        }

        fft.Forward(input.Data(), real.Data(), imag.Data());
        double worst = 0.0;
        for (uint32 bin = 0; bin < fft.BinCount(); ++bin) {
            double sumReal = 0.0;
            double sumImag = 0.0;
            for (uint32 index = 0; index < size; ++index) {
                const double angle = FftTestTwoPi * static_cast<double>(bin) *
                                     static_cast<double>(index) / static_cast<double>(size);
                sumReal += static_cast<double>(input[index]) * platform::PlatformMath::Cos(angle);
                sumImag -= static_cast<double>(input[index]) * platform::PlatformMath::Sin(angle);
            }

            worst = math::Max(worst, math::Abs(sumReal - static_cast<double>(real[bin])));
            worst = math::Max(worst, math::Abs(sumImag - static_cast<double>(imag[bin])));
        }

        CHECK(worst < 1.0e-3);
        CHECK(imag[0] == 0.0f);
        CHECK(imag[size / 2] == 0.0f);
    }
}

// 임펄스(x[0] = 1)는 모든 bin이 1 + 0i이고, bin 5의 코사인은 그 bin만 N/2다.
TEST(Audio_RealFftKnownSignals) {
    SystemAllocator allocator;
    constexpr uint32 Size = 512;
    constexpr uint32 Bin = 5;
    RealFft fft = MakeFft(Size, allocator);
    Array<float> input = MakeFloats(allocator, Size);
    Array<float> real = MakeFloats(allocator, fft.BinCount());
    Array<float> imag = MakeFloats(allocator, fft.BinCount());
    input[0] = 1.0f;
    fft.Forward(input.Data(), real.Data(), imag.Data());
    for (uint32 bin = 0; bin < fft.BinCount(); ++bin) {
        CHECK(math::Abs(real[bin] - 1.0f) < 1.0e-5f);
        CHECK(math::Abs(imag[bin]) < 1.0e-5f);
    }

    for (uint32 index = 0; index < Size; ++index) {
        input[index] = static_cast<float>(platform::PlatformMath::Cos(
            FftTestTwoPi * Bin * static_cast<double>(index) / static_cast<double>(Size)));
    }

    fft.Forward(input.Data(), real.Data(), imag.Data());
    for (uint32 bin = 0; bin < fft.BinCount(); ++bin) {
        const float expected = bin == Bin ? static_cast<float>(Size) / 2.0f : 0.0f;
        CHECK(math::Abs(real[bin] - expected) < 1.0e-3f);
        CHECK(math::Abs(imag[bin]) < 1.0e-3f);
    }
}

// 크기 밖(2의 거듭제곱이 아님·범위 밖)은 InvalidArgument다.
TEST(Audio_RealFftRejectsSizes) {
    SystemAllocator allocator;
    const uint32 sizes[] = {0, 32, 100, 1000, MaxRealFftSize * 2};
    for (const uint32 size : sizes) {
        CHECK(RealFft::TryCreate(size, allocator).Error() == ErrorCode::InvalidArgument);
    }
}

} // namespace real_fft_tests_file
