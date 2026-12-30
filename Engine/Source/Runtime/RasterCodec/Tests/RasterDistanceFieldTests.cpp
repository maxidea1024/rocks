#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RasterCodec/RasterDistanceField.h>
#include <TestSupport/Test.h>

// 부호 있는 거리장 시험이다(Docs/Design/UiToolkit 43.8절 2): 축에 나란한 경계는 정확하고, 부분
// 덮임 원은 해석 거리와 작은 오차 안이며, 잘못된 입력은 출력을 바꾸지 않는다.
namespace raster_distance_field_tests_file {

using namespace rocks;

// 축 경계 거리의 허용 오차다(float 계산).
constexpr float DistanceFieldExactTolerance = 1e-4f;

// 부분 덮임 날카로운 바깥 모서리의 허용 오차다(덮임만으로는 모서리 뾰족함을 모른다, 측정 0.34).
constexpr float DistanceFieldCornerTolerance = 0.4f;

// 부분 덮임 원의 허용 오차다(경계 가까운 띠, 화소 단위, 측정 0.05).
constexpr float DistanceFieldCircleTolerance = 0.08f;

// 경계에서 이 거리 안 화소만 본다(유리 턱·합치기 띠).
constexpr float DistanceFieldCheckedBand = 6.0f;

// 덮임을 셀 때 화소 한 변의 표본 수다.
constexpr int32 DistanceFieldCoverageSamples = 16;

// 화소 (x, y)(중심 = 정수 좌표, 화소는 ±0.5)에서 signedDistance(px, py) <= 0인 몫이다.
template <typename Shape>
float ShapeCoverage(int32 x, int32 y, const Shape& signedDistance) noexcept {
    int32 covered = 0;
    for (int32 sy = 0; sy < DistanceFieldCoverageSamples; ++sy) {
        for (int32 sx = 0; sx < DistanceFieldCoverageSamples; ++sx) {
            const float px = static_cast<float>(x) - 0.5f +
                             (static_cast<float>(sx) + 0.5f) / DistanceFieldCoverageSamples;
            const float py = static_cast<float>(y) - 0.5f +
                             (static_cast<float>(sy) + 0.5f) / DistanceFieldCoverageSamples;
            if (signedDistance(px, py) <= 0.0f) {
                ++covered;
            }
        }
    }

    return static_cast<float>(covered) /
           static_cast<float>(DistanceFieldCoverageSamples * DistanceFieldCoverageSamples);
}

// size² 격자에 모양을 덮임으로 그려 거리장을 만들고, 띠 안 화소의 최대 오차를 worst에 적는다.
// 띠 안 화소는 부호도 맞아야 한다(경계에서 0.5 안은 덮임 0.5 경계라 뺀다). 준비가 실패하면 worst는
// DistanceFieldUnreached 그대로라 허용치 검사도 실패한다.
template <typename Shape>
void MeasureWorstShapeError(uint32 size, const Shape& signedDistance, float& worst) noexcept {
    worst = raster::DistanceFieldUnreached;
    SystemAllocator allocator;
    Array<float> coverage(allocator);
    Array<float> distances(allocator);
    REQUIRE(coverage.TryResize(size * size));
    REQUIRE(distances.TryResize(size * size));
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            coverage[y * size + x] =
                ShapeCoverage(static_cast<int32>(x), static_cast<int32>(y), signedDistance);
        }
    }

    REQUIRE(raster::BuildSignedDistanceField(coverage.View(), size, size, distances.View()));
    float measured = 0.0f;
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const float expected = signedDistance(static_cast<float>(x), static_cast<float>(y));
            if (math::Abs(expected) > DistanceFieldCheckedBand) {
                continue;
            }

            const float actual = distances[y * size + x];
            CHECK((actual < 0.0f) == (expected < 0.0f) || math::Abs(expected) < 0.5f);
            measured = math::Max(measured, math::Abs(actual - expected));
        }
    }

    worst = measured;
}

// 상자 [lo, hi]²까지의 부호 거리다(안쪽 음수).
float BoxDistance(float x, float y, float lo, float hi) noexcept {
    const float qx = math::Max(lo - x, x - hi);
    const float qy = math::Max(lo - y, y - hi);
    const float ox = math::Max(qx, 0.0f);
    const float oy = math::Max(qy, 0.0f);
    return math::Sqrt(ox * ox + oy * oy) + math::Min(math::Max(qx, qy), 0.0f);
}

TEST(RasterDistanceField_BinaryBoxIsExactAlongEdges) {
    SystemAllocator allocator;
    constexpr uint32 size = 16;
    constexpr uint32 first = 4;
    constexpr uint32 last = 11;
    Array<float> coverage(allocator);
    Array<float> distances(allocator);
    REQUIRE(coverage.TryResize(size * size));
    REQUIRE(distances.TryResize(size * size));
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const bool inside = x >= first && x <= last && y >= first && y <= last;
            coverage[y * size + x] = inside ? 1.0f : 0.0f;
        }
    }

    REQUIRE(raster::BuildSignedDistanceField(coverage.View(), size, size, distances.View()));

    // 상자 변은 화소 변이다: 3.5와 11.5.
    const float lo = static_cast<float>(first) - 0.5f;
    const float hi = static_cast<float>(last) + 0.5f;
    // 0·1 경계 조각은 화소 변 그 자체라 모서리 바깥(가장 가까운 점이 꼭짓점)까지 정확하다.
    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const float expected =
                BoxDistance(static_cast<float>(x), static_cast<float>(y), lo, hi);
            CHECK(math::Abs(distances[y * size + x] - expected) <= DistanceFieldExactTolerance);
        }
    }

    CHECK(distances[7 * size + 0] == 3.5f);
    CHECK(distances[7 * size + 4] == -0.5f);
    CHECK(distances[7 * size + 7] == -3.5f);
}

TEST(RasterDistanceField_PartialCoverageCircleMatchesAnalyticDistance) {
    struct Circle {
        uint32 size;
        float centerX;
        float centerY;
        float radius;
    };

    // 중간·작은(곡률 큼)·큰 원이다. 중심은 화소 격자와 어긋나게 둔다.
    constexpr Circle circles[] = {
        {40, 19.3f, 20.6f, 12.4f}, {40, 20.0f, 20.0f, 6.3f}, {64, 31.7f, 30.2f, 25.1f}};
    for (const Circle& circle : circles) {
        float worst = 0.0f;
        MeasureWorstShapeError(
            circle.size,
            [&circle](float x, float y) noexcept {
                const float dx = x - circle.centerX;
                const float dy = y - circle.centerY;
                return math::Sqrt(dx * dx + dy * dy) - circle.radius;
            },
            worst);
        CHECK(worst <= DistanceFieldCircleTolerance);
    }
}

TEST(RasterDistanceField_RotatedSquareCornersStayWithinCornerTolerance) {
    constexpr float centerX = 19.6f;
    constexpr float centerY = 20.3f;
    constexpr float half = 10.2f;
    constexpr float angle = 0.4f;
    const float c = math::Cos(angle);
    const float s = math::Sin(angle);
    float worst = 0.0f;
    MeasureWorstShapeError(
        40,
        [=](float x, float y) noexcept {
            const float localX = (x - centerX) * c + (y - centerY) * s;
            const float localY = -(x - centerX) * s + (y - centerY) * c;
            return BoxDistance(localX, localY, -half, half);
        },
        worst);
    CHECK(worst <= DistanceFieldCornerTolerance);
}

TEST(RasterDistanceField_EmptyAndFullGrids) {
    SystemAllocator allocator;
    constexpr uint32 width = 5;
    constexpr uint32 height = 3;
    Array<float> coverage(allocator);
    Array<float> distances(allocator);
    REQUIRE(coverage.TryResize(width * height));
    REQUIRE(distances.TryResize(width * height));

    for (float& value : coverage) {
        value = 0.0f;
    }

    REQUIRE(raster::BuildSignedDistanceField(coverage.View(), width, height, distances.View()));
    for (const float value : distances) {
        CHECK(value == raster::DistanceFieldUnreached);
    }

    // 꽉 찬 격자는 격자 사각형 모양이다(격자 밖은 덮임 0).
    for (float& value : coverage) {
        value = 1.0f;
    }

    REQUIRE(raster::BuildSignedDistanceField(coverage.View(), width, height, distances.View()));
    CHECK(math::Abs(distances[1 * width + 2] - (-1.5f)) <= DistanceFieldExactTolerance);
    CHECK(math::Abs(distances[1 * width + 0] - (-0.5f)) <= DistanceFieldExactTolerance);
}

TEST(RasterDistanceField_RejectsInvalidInput) {
    SystemAllocator allocator;
    constexpr uint32 width = 4;
    constexpr uint32 height = 4;
    constexpr float sentinel = 7.0f;
    Array<float> coverage(allocator);
    Array<float> distances(allocator);
    REQUIRE(coverage.TryResize(width * height));
    REQUIRE(distances.TryResize(width * height));
    for (float& value : coverage) {
        value = 0.5f;
    }

    for (float& value : distances) {
        value = sentinel;
    }

    auto expectRejected = [&](Result<void> result) {
        CHECK(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        for (const float value : distances) {
            CHECK(value == sentinel);
        }
    };

    expectRejected(raster::BuildSignedDistanceField(coverage.View(), 0, height, distances.View()));
    expectRejected(
        raster::BuildSignedDistanceField(coverage.View(), width, height - 1, distances.View()));
    expectRejected(raster::BuildSignedDistanceField(
        coverage.View(), raster::MaxDistanceFieldDimension + 1, 1, distances.View()));
    coverage[5] = platform::PlatformMath::QuietNaN<float>();
    expectRejected(
        raster::BuildSignedDistanceField(coverage.View(), width, height, distances.View()));
}

} // namespace raster_distance_field_tests_file
