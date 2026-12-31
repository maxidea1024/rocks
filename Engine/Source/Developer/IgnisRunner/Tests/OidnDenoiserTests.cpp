// OIDN denoiser 시험(Docs/Design/Ignis 14.15.6·14.15.10절): 잡음이 줄고 고른 값은 그대로인지,
// 나누는 방법·앞서 거른 그림·함께 도는 수가 결과를 바꾸지 않는지, 64의 배수가 아닌 크기와 빈 texel,
// 메모리 상한과 취소를 본다.
#include "../../IgnisCore/Tests/BakeSerialSplitter.h"
#include "../Private/BakeDenoiser.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::oidn_denoiser_tests_file {

namespace {

constexpr uint32 Hq = LightmapHqCoefficientIndex;
constexpr uint32 Lq = LightmapLqCoefficientIndex;
constexpr uint64 LargeBudget = uint64{4} << 30;
constexpr LightmapLayers AllLayers{LightmapLowQuality::Separate, true};

// 층마다의 값이다. 색 둘, 방향 둘, 하늘 가림의 순서다.
constexpr uint32 LayerCount = LightmapCoefficientCount + 1;

const Vec3& LayerOf(const LightmapTexelValue& texel, uint32 layer) noexcept {
    return layer < LightmapCoefficientCount ? texel.coefficients[layer] : texel.skyOcclusion;
}

struct Image {
    Image(Allocator& allocator, uint32 imageWidth, uint32 imageHeight) noexcept
        : texels(allocator), width(imageWidth), height(imageHeight) {
        CHECK(static_cast<bool>(texels.TryResize(static_cast<usize>(imageWidth) * imageHeight)));
    }

    LightmapTexelValue& At(uint32 x, uint32 y) noexcept {
        return texels[static_cast<usize>(y) * width + x];
    }

    // 매끈하게 바뀌는 값에 고른 잡음을 더한다. noise가 0이면 매끈한 값이다. 층마다 값이 다르다.
    void Fill(float noise, uint32 seed) noexcept {
        RandomStream random(seed);
        for (uint32 y = 0; y < height; ++y) {
            for (uint32 x = 0; x < width; ++x) {
                const float u = static_cast<float>(x) / 128.0f;
                const float v = static_cast<float>(y) / 128.0f;
                const auto jitter = [&]() noexcept {
                    return noise * random.NextFloatInRange(-1.0f, 1.0f);
                };
                const auto color = [&](float base) noexcept {
                    const float value = base + u + 0.5f * v;
                    return value * (1.0f + jitter());
                };
                const auto direction = [&](float base) noexcept {
                    return base * (u - 0.4f * v) + 0.5f * jitter();
                };
                LightmapTexelValue& texel = At(x, y);
                texel.mapped = true;
                texel.coefficients[Hq] = Vec3(color(0.4f), color(0.6f), color(0.8f));
                texel.coefficients[Lq] = Vec3(color(1.0f), color(0.5f), color(0.3f));
                texel.coefficients[Hq + 1] =
                    Vec3(direction(0.4f), direction(-0.3f), direction(0.2f));
                texel.coefficients[Lq + 1] =
                    Vec3(direction(-0.2f), direction(0.4f), direction(0.3f));
                texel.skyOcclusion = Vec3(direction(0.2f), direction(0.1f), direction(-0.4f));
            }
        }
    }

    bool CopyFrom(const Image& other) noexcept {
        return texels.TryResize(0) && texels.TryAppend(other.texels.View());
    }

    Array<LightmapTexelValue> texels;
    uint32 width;
    uint32 height;
};

float ErrorBetween(const Image& left, const Image& right, uint32 layer) noexcept {
    double sum = 0.0;
    for (usize texel = 0; texel < left.texels.Size(); ++texel) {
        const Vec3 difference =
            LayerOf(left.texels[texel], layer) - LayerOf(right.texels[texel], layer);
        sum += static_cast<double>(difference.LengthSquared());
    }

    return platform::PlatformMath::Sqrt(
        static_cast<float>(sum / static_cast<double>(left.texels.Size())));
}

bool IsSame(const LightmapTexelValue& left, const LightmapTexelValue& right) noexcept {
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        if (platform::MemoryCompare(&LayerOf(left, layer), &LayerOf(right, layer), sizeof(Vec3)) !=
            0) {
            return false;
        }
    }

    return left.mapped == right.mapped;
}

bool IsSame(const Image& left, const Image& right) noexcept {
    if (left.texels.Size() != right.texels.Size()) {
        return false;
    }

    for (usize texel = 0; texel < left.texels.Size(); ++texel) {
        if (!IsSame(left.texels[texel], right.texels[texel])) {
            return false;
        }
    }

    return true;
}

// 조각을 scheduler의 스레드에 나눈다.
class ThreadSplitter final : public BakeWorkSplitter {
public:
    ThreadSplitter(WorkerScheduler& scheduler, Allocator& allocator) noexcept
        : scheduler_(scheduler), allocator_(allocator) {
    }

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        auto done =
            ParallelFor(scheduler_, allocator_, count, [&](usize begin, usize end) noexcept {
                for (usize index = begin; index < end; ++index) {
                    if (const ErrorCode error = piece(body, index); error != ErrorCode::None) {
                        return error;
                    }
                }

                return ErrorCode::None;
            });
        return done ? ErrorCode::None : done.Error();
    }

    void AddProgress(uint64) noexcept override {
    }

private:
    WorkerScheduler& scheduler_;
    Allocator& allocator_;
};

// 정한 수의 조각을 돌린 뒤 취소된 것으로 답한다.
class CancellingSplitter final : public BakeWorkSplitter {
public:
    explicit CancellingSplitter(usize pieces) noexcept : left_(pieces) {
    }

    ErrorCode RunPieces(usize count, Piece piece, const void* body) noexcept override {
        for (usize index = 0; index < count; ++index) {
            if (left_ == 0) {
                return ErrorCode::Cancelled;
            }

            --left_;
            if (const ErrorCode error = piece(body, index); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    }

    void AddProgress(uint64) noexcept override {
    }

private:
    usize left_;
};

class OidnFixture {
public:
    explicit OidnFixture(uint64 budgetBytes = LargeBudget) noexcept : budget(budgetBytes) {
        BakeSceneSettings settings;
        settings.denoise = LightBakeDenoiseMode::OnCompletion;
        settings.denoiser = LightBakeDenoiser::Oidn;
        auto made = MakeBakeDenoiser(settings, budget, allocator);
        CHECK(static_cast<bool>(made));
        if (made) {
            denoiser = static_cast<UniquePtr<BakeDenoiser>&&>(made.Value());
        }
    }

    ErrorCode Prepare(uint32 width, uint32 height, uint32 parallel = 1) noexcept {
        const BakeImageSize size{width, height};
        BakeDenoiseBatch batch;
        batch.images = Span<const BakeImageSize>(&size, 1);
        batch.parallel = parallel;
        batch.callerBytesPerImage = size.TexelCount() * sizeof(LightmapTexelValue);
        auto prepared = denoiser->PrepareBatch(batch);
        ready = prepared ? prepared.Value() : 0;
        return prepared ? ErrorCode::None : prepared.Error();
    }

    ErrorCode Denoise(Image& image, BakeWorkSplitter& splitter,
                      const LightmapLayers& layers = AllLayers) noexcept {
        return denoiser->Denoise(BakeDenoiseImage{image.texels, image.width, image.height, layers},
                                 splitter, allocator);
    }

    // 준비부터 한 스레드로 끝까지 한다.
    bool Run(Image& image, const LightmapLayers& layers = AllLayers) noexcept {
        BakeSerialSplitter splitter;
        return Prepare(image.width, image.height) == ErrorCode::None &&
               Denoise(image, splitter, layers) == ErrorCode::None;
    }

    SystemAllocator allocator;
    BakeMemoryBudget budget;
    UniquePtr<BakeDenoiser> denoiser;
    // 마지막 Prepare가 돌려준 함께 도는 수다.
    uint32 ready = 0;
};

} // namespace

TEST(OidnDenoiser_IdentityNamesTheLibrary) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    const StringView identity = fixture.denoiser->Identity();
    CHECK(identity.StartsWith("oidn 2.5.1 "));
    CHECK(identity.Contains("ispc"));

    // 하지 않으면 라이브러리를 부르지 않는다.
    BakeSceneSettings settings;
    settings.denoise = LightBakeDenoiseMode::None;
    settings.denoiser = LightBakeDenoiser::Oidn;
    auto none = MakeBakeDenoiser(settings, fixture.budget, fixture.allocator);
    REQUIRE(none);
    CHECK(none.Value()->Identity() == StringView("none"));
}

TEST(OidnDenoiser_ReducesNoise) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image clean(fixture.allocator, 128, 128);
    Image noisy(fixture.allocator, 128, 128);
    clean.Fill(0.0f, 1);
    noisy.Fill(0.3f, 1);
    Image out(fixture.allocator, 128, 128);
    REQUIRE((out.CopyFrom(noisy) && fixture.Run(out)));
    constexpr float MaxRemaining = 0.4f;
    // 하늘 가림은 부호 있는 √에서 거르므로 0 근처의 평균이 치우친다.
    constexpr float MaxSkyRemaining = 0.6f;
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        const float limit = layer + 1 == LayerCount ? MaxSkyRemaining : MaxRemaining;
        CHECK(ErrorBetween(out, clean, layer) < limit * ErrorBetween(noisy, clean, layer));
    }
}

TEST(OidnDenoiser_KeepsConstants) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image flat(fixture.allocator, 64, 64);
    for (LightmapTexelValue& texel : flat.texels) {
        texel.mapped = true;
        texel.coefficients[Hq] = Vec3(0.5f, 0.25f, 1.0f);
        texel.coefficients[Lq] = Vec3(1.0f, 1.0f, 1.0f);
        texel.coefficients[Hq + 1] = Vec3(0.25f, -0.25f, 0.4f);
        texel.coefficients[Lq + 1] = Vec3(0.0f, 0.3f, 0.3f);
        texel.skyOcclusion = Vec3(0.0f, 0.0f, 0.6f);
    }

    Image out(fixture.allocator, 64, 64);
    REQUIRE((out.CopyFrom(flat) && fixture.Run(out)));
    constexpr float Tolerance = 0.04f;
    for (uint32 layer = 0; layer < LayerCount; ++layer) {
        CHECK(ErrorBetween(out, flat, layer) < Tolerance);
    }
}

// 켜지 않은 층은 그대로 두고, LQ가 HQ와 같은 장면은 복사한다.
TEST(OidnDenoiser_FollowsLayers) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image noisy(fixture.allocator, 64, 64);
    noisy.Fill(0.3f, 2);
    Image all(fixture.allocator, 64, 64);
    Image high(fixture.allocator, 64, 64);
    Image same(fixture.allocator, 64, 64);
    REQUIRE((all.CopyFrom(noisy) && high.CopyFrom(noisy) && same.CopyFrom(noisy)));
    REQUIRE((fixture.Run(all) && fixture.Run(high, LightmapLayers{}) &&
             fixture.Run(same, LightmapLayers{LightmapLowQuality::SameAsHigh, false})));
    CHECK(ErrorBetween(high, all, Hq) == 0.0f);
    CHECK(ErrorBetween(high, all, Hq + 1) == 0.0f);
    CHECK(ErrorBetween(high, noisy, Lq) == 0.0f);
    CHECK(ErrorBetween(high, noisy, Lq + 1) == 0.0f);
    CHECK(ErrorBetween(high, noisy, LightmapCoefficientCount) == 0.0f);
    CHECK(ErrorBetween(same, noisy, LightmapCoefficientCount) == 0.0f);
    bool isCopied = true;
    for (const LightmapTexelValue& texel : same.texels) {
        isCopied = isCopied && texel.coefficients[Lq] == texel.coefficients[Hq] &&
                   texel.coefficients[Lq + 1] == texel.coefficients[Hq + 1];
    }

    CHECK(isCopied);
}

// 64의 배수가 아닌 그림은 가장자리를 늘인 그림과 byte까지 같다. 줄 길이를 잘못 세면 어긋난다.
TEST(OidnDenoiser_ExtendsEdges) {
    constexpr uint32 Width = 70;
    constexpr uint32 Height = 50;
    constexpr uint32 PaddedWidth = 128;
    constexpr uint32 PaddedHeight = 64;
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image image(fixture.allocator, Width, Height);
    image.Fill(0.3f, 3);
    Image padded(fixture.allocator, PaddedWidth, PaddedHeight);
    for (uint32 y = 0; y < PaddedHeight; ++y) {
        for (uint32 x = 0; x < PaddedWidth; ++x) {
            padded.At(x, y) = image.At(math::Min(x, Width - 1), math::Min(y, Height - 1));
        }
    }

    REQUIRE((fixture.Run(image) && fixture.Run(padded)));
    uint32 differences = 0;
    for (uint32 y = 0; y < Height; ++y) {
        for (uint32 x = 0; x < Width; ++x) {
            differences += IsSame(image.At(x, y), padded.At(x, y)) ? 0 : 1;
        }
    }

    CHECK(differences == 0);
}

// 덮이지 않은 texel의 값은 읽지도 바꾸지도 않는다. 그 자리는 이웃 값으로 채워 넣는다.
TEST(OidnDenoiser_IgnoresUnmappedValues) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image black(fixture.allocator, 64, 64);
    black.Fill(0.2f, 4);
    const auto isHole = [](uint32 x, uint32 y) noexcept { return x >= 20 && x < 30 && y > 12; };
    Image bright(fixture.allocator, 64, 64);
    REQUIRE(bright.CopyFrom(black));
    const float nan = platform::PlatformMath::QuietNaN<float>();
    for (uint32 y = 0; y < 64; ++y) {
        for (uint32 x = 0; x < 64; ++x) {
            if (isHole(x, y)) {
                black.At(x, y) = LightmapTexelValue{};
                bright.At(x, y) = LightmapTexelValue{};
                bright.At(x, y).coefficients[Hq] = Vec3(1.0e6f, 1.0e6f, nan);
            }
        }
    }

    REQUIRE((fixture.Run(black) && fixture.Run(bright)));
    uint32 differences = 0;
    for (uint32 y = 0; y < 64; ++y) {
        for (uint32 x = 0; x < 64; ++x) {
            if (isHole(x, y)) {
                CHECK(!black.At(x, y).mapped);
                CHECK(black.At(x, y).coefficients[Hq] == Vec3());
                CHECK(bright.At(x, y).coefficients[Hq].x == 1.0e6f);
            } else {
                differences += IsSame(black.At(x, y), bright.At(x, y)) ? 0 : 1;
            }
        }
    }

    CHECK(differences == 0);
}

// 유한하지 않은 결과를 그대로 넘기지 않는다.
TEST(OidnDenoiser_NeverReturnsInfiniteValues) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image image(fixture.allocator, 64, 64);
    image.Fill(0.0f, 5);
    for (LightmapTexelValue& texel : image.texels) {
        texel.skyOcclusion = Vec3(NumericLimits<float>::Max(), 0.0f, 0.0f);
    }

    BakeSerialSplitter splitter;
    REQUIRE(fixture.Prepare(64, 64) == ErrorCode::None);
    const ErrorCode error = fixture.Denoise(image, splitter);
    bool isFinite = true;
    for (const LightmapTexelValue& texel : image.texels) {
        isFinite = isFinite && math::IsFinite(texel.skyOcclusion.x);
    }

    CHECK((error == ErrorCode::DependencyFailed || (error == ErrorCode::None && isFinite)));
}

TEST(OidnDenoiser_IgnoresHowWorkIsSplit) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    WorkerScheduler scheduler(fixture.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    Image noisy(fixture.allocator, 150, 90);
    noisy.Fill(0.3f, 6);
    Image first(fixture.allocator, 150, 90);
    REQUIRE((first.CopyFrom(noisy) && fixture.Run(first)));

    BakeSerialSplitter reversed(true);
    ThreadSplitter threads(scheduler, fixture.allocator);
    for (BakeWorkSplitter* splitter :
         {static_cast<BakeWorkSplitter*>(&reversed), static_cast<BakeWorkSplitter*>(&threads)}) {
        Image again(fixture.allocator, 150, 90);
        REQUIRE(again.CopyFrom(noisy));
        CHECK(fixture.Denoise(again, *splitter) == ErrorCode::None);
        CHECK(IsSame(first, again));
    }

    CHECK(static_cast<bool>(scheduler.Shutdown()));
}

// 앞서 거른 그림이나 버렸다 다시 만든 필터가 결과를 바꾸지 않는다.
TEST(OidnDenoiser_IgnoresEarlierImages) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image noisy(fixture.allocator, 64, 64);
    noisy.Fill(0.3f, 7);
    Image first(fixture.allocator, 64, 64);
    REQUIRE((first.CopyFrom(noisy) && fixture.Run(first)));

    // 크기마다 필터가 둘이므로 남겨 두는 여덟 개를 넘긴다.
    for (const uint32 width : {128u, 192u, 256u, 320u, 384u}) {
        Image other(fixture.allocator, width, 64);
        other.Fill(0.5f, width);
        REQUIRE(fixture.Run(other));
    }

    Image again(fixture.allocator, 64, 64);
    REQUIRE((again.CopyFrom(noisy) && fixture.Run(again)));
    CHECK(IsSame(first, again));

    // 필터를 상한에 돌려준 뒤에도 같다.
    fixture.denoiser->ReleaseBatch();
    CHECK(fixture.budget.UsedBytes() == 0);
    Image released(fixture.allocator, 64, 64);
    REQUIRE((released.CopyFrom(noisy) && fixture.Run(released)));
    CHECK(IsSame(first, released));
}

// 상한이 좁으면 함께 도는 수를 줄이고, 필터를 빌리지 못한 그림은 기다렸다가 같은 결과를 낸다.
TEST(OidnDenoiser_WaitsForFiltersWithinBudget) {
    constexpr uint32 ImageCount = 8;
    constexpr uint32 WorkerCount = 3;
    // 필터 묶음 하나는 들고 넷은 들지 않는다.
    constexpr uint64 Budget = uint64{100} << 20;
    OidnFixture fixture(Budget);
    REQUIRE(fixture.denoiser);
    WorkerScheduler scheduler(fixture.allocator);
    WorkerSchedulerConfig config;
    config.workerCount = WorkerCount;
    REQUIRE(scheduler.Start(config));

    Image noisy(fixture.allocator, 64, 64);
    noisy.Fill(0.3f, 8);
    Image expected(fixture.allocator, 64, 64);
    REQUIRE((expected.CopyFrom(noisy) && fixture.Run(expected)));
    const uint64 oneSet = fixture.budget.UsedBytes();
    CHECK(oneSet > 0);
    CHECK(oneSet * (WorkerCount + 1) > Budget);

    REQUIRE(fixture.Prepare(64, 64, WorkerCount + 1) == ErrorCode::None);
    CHECK((fixture.ready >= 1 && fixture.ready <= WorkerCount));
    CHECK(fixture.budget.UsedBytes() <= Budget);
    CHECK(!fixture.budget.WasRefused());
    bool isSame[ImageCount] = {};
    auto done =
        ParallelFor(scheduler, fixture.allocator, ImageCount, [&](usize begin, usize end) noexcept {
            for (usize index = begin; index < end; ++index) {
                Image image(fixture.allocator, 64, 64);
                BakeSerialSplitter splitter;
                isSame[index] = image.CopyFrom(noisy) &&
                                fixture.Denoise(image, splitter) == ErrorCode::None &&
                                IsSame(image, expected);
            }

            return ErrorCode::None;
        });
    CHECK(static_cast<bool>(done));
    for (const bool same : isSame) {
        CHECK(same);
    }

    CHECK(static_cast<bool>(scheduler.Shutdown()));
    fixture.denoiser.Reset();
    CHECK(fixture.budget.UsedBytes() == 0);
}

TEST(OidnDenoiser_FailsWithoutRoomForOneFilter) {
    constexpr uint64 Budget = uint64{40} << 20;
    OidnFixture fixture(Budget);
    REQUIRE(fixture.denoiser);
    CHECK(fixture.Prepare(256, 256, 4) == ErrorCode::OutOfMemory);
    CHECK(fixture.budget.WasRefused());
    CHECK(fixture.budget.RefusedRequestBytes() > Budget);
    fixture.denoiser.Reset();
    CHECK(fixture.budget.UsedBytes() == 0);
}

// 도중에 취소해도 필터가 상하지 않는다.
TEST(OidnDenoiser_CancelsAndRecovers) {
    OidnFixture fixture;
    REQUIRE(fixture.denoiser);
    Image noisy(fixture.allocator, 64, 64);
    noisy.Fill(0.3f, 9);
    REQUIRE(fixture.Prepare(64, 64) == ErrorCode::None);
    for (const usize pieces : {usize{0}, usize{200}, usize{400}}) {
        Image cancelled(fixture.allocator, 64, 64);
        REQUIRE(cancelled.CopyFrom(noisy));
        CancellingSplitter splitter(pieces);
        CHECK(fixture.Denoise(cancelled, splitter) == ErrorCode::Cancelled);
    }

    Image after(fixture.allocator, 64, 64);
    Image fresh(fixture.allocator, 64, 64);
    REQUIRE((after.CopyFrom(noisy) && fresh.CopyFrom(noisy)));
    OidnFixture other;
    REQUIRE((fixture.Run(after) && other.Run(fresh)));
    CHECK(IsSame(after, fresh));
}

} // namespace rocks::ignis::test::oidn_denoiser_tests_file
