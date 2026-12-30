// math::Fft 시험이다(Docs/Design/Terrain 8.9.2절): 정의대로 계산한 DFT와 비교, 되돌리기, 길이 1과
// 소수 길이, 할당 실패.
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Fft.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::math_fft_tests_file {

namespace {

constexpr double FftTolerance = 1.0e-9;
constexpr uint32 FftSmallSizes = 64;
constexpr uint32 FftLargePrime = 1021;

struct FftValues {
    explicit FftValues(uint32 size) noexcept {
        REQUIRE(real.TryResize(size) && imaginary.TryResize(size));
        for (uint32 index = 0; index < size; ++index) {
            // 되풀이되지 않는 무늬다.
            real[index] = static_cast<double>((index * 37 + 11) % 101) / 101.0 - 0.3;
            imaginary[index] = static_cast<double>((index * 53 + 7) % 89) / 89.0 - 0.6;
        }
    }

    SystemAllocator allocator;
    Array<double> real{allocator};
    Array<double> imaginary{allocator};
};

bool MatchesDefinition(uint32 size) noexcept {
    FftValues input(size);
    FftValues output(size);
    auto fft = math::Fft::TryCreate(size, input.allocator);
    if (!fft || fft.Value().Size() != size) {
        return false;
    }

    fft.Value().Forward(output.real.View(), output.imaginary.View());
    for (uint32 bin = 0; bin < size; ++bin) {
        double real = 0.0;
        double imaginary = 0.0;
        for (uint32 index = 0; index < size; ++index) {
            const uint64 turn = static_cast<uint64>(bin) * index % size;
            const double angle =
                -math::TwoPi<double> * static_cast<double>(turn) / static_cast<double>(size);
            const double cosine = math::Cos(angle);
            const double sine = math::Sin(angle);
            real += input.real[index] * cosine - input.imaginary[index] * sine;
            imaginary += input.real[index] * sine + input.imaginary[index] * cosine;
        }

        const double tolerance = FftTolerance * static_cast<double>(size);
        if (math::Abs(output.real[bin] - real) > tolerance ||
            math::Abs(output.imaginary[bin] - imaginary) > tolerance) {
            return false;
        }
    }

    fft.Value().Inverse(output.real.View(), output.imaginary.View());
    for (uint32 index = 0; index < size; ++index) {
        const double scale = static_cast<double>(size);
        if (math::Abs(output.real[index] / scale - input.real[index]) > FftTolerance ||
            math::Abs(output.imaginary[index] / scale - input.imaginary[index]) > FftTolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(MathFft_MatchesDefinition) {
    for (uint32 size = 1; size <= FftSmallSizes; ++size) {
        CHECK(MatchesDefinition(size));
    }

    CHECK(MatchesDefinition(FftLargePrime));
    CHECK(MatchesDefinition(1024));
}

TEST(MathFft_RejectsSizes) {
    SystemAllocator allocator;
    CHECK(math::Fft::TryCreate(0, allocator).Error() == ErrorCode::InvalidArgument);
    CHECK(math::Fft::TryCreate(math::Fft::MaxSize + 1, allocator).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(MathFft_AllocationFailure) {
    for (const uint32 size : {8u, 7u}) {
        SystemAllocator backing;
        NFailAllocator allocator(backing);
        CHECK(math::Fft::TryCreate(size, allocator).IsOk());
        const uint64 attempts = allocator.Attempts();
        CHECK(attempts > 0);
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            allocator.FailOnAttempt(attempt);
            CHECK(math::Fft::TryCreate(size, allocator).Error() == ErrorCode::OutOfMemory);
        }
    }
}

} // namespace rocks::test::math_fft_tests_file
