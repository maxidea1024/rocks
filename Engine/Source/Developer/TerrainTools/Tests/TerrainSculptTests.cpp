// Sculpt, Erase, Smooth, Noise 식의 시험이다(Docs/Design/Terrain 8.9.2절 — 에디터 데이터 빌드). UE
// LandscapeEdModePaintTools.cpp의 식을 정점마다 곧이곧대로 계산한 참조와 비교한다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <TerrainTools/Sculpt/TerrainNoiseMode.h>
#include <TerrainTools/Sculpt/TerrainSculpt.h>
#include <TestSupport/Test.h>

#include "TerrainSculptTestSupport.h"

namespace rocks::test::terrain_sculpt::sculpt_tests_file {

namespace {

constexpr int32 FormulaMaxHeight = 65535;
constexpr int32 FormulaMiddle = 32768;
constexpr uint32 FormulaSeed = 7;
constexpr uint32 FormulaWholeRange = 65536;
constexpr double FormulaHeightScale = 1.0 / 128.0;

int32 FormulaClamp(int32 value) noexcept {
    return math::Clamp(value, 0, FormulaMaxHeight);
}

float FormulaLerp(float from, float to, float amount) noexcept {
    return from + amount * (to - from);
}

Vec3d FormulaVertex(const TerrainHeightGrid& grid, int32 x, int32 y, const Vec3d& scale) noexcept {
    return Vec3d(static_cast<double>(x) * scale.x, static_cast<double>(y) * scale.y,
                 static_cast<double>(grid.At(x, y)) * scale.z * FormulaHeightScale);
}

// 칸 (x, y)의 두 면 가운데 하나의 법선이다. 격자 밖의 칸은 0이다.
Vec3d FormulaFace(const TerrainHeightGrid& grid, int32 x, int32 y, bool isFirst,
                  const Vec3d& scale) noexcept {
    const Vec3d zero(0.0, 0.0, 0.0);
    if (x < grid.bounds.min.x || y < grid.bounds.min.y || x + 1 >= grid.bounds.max.x ||
        y + 1 >= grid.bounds.max.y) {
        return zero;
    }

    const Vec3d a = FormulaVertex(grid, x, y, scale);
    const Vec3d b = FormulaVertex(grid, x + 1, y, scale);
    const Vec3d c = FormulaVertex(grid, x + 1, y + 1, scale);
    const Vec3d d = FormulaVertex(grid, x, y + 1, scale);
    return (isFirst ? Cross(b - a, c - b) : Cross(d - c, a - d)).NormalizedOr(zero);
}

// 정점을 둘러싼 여섯 면의 평균 법선이다.
Vec3d FormulaNormal(const TerrainHeightGrid& grid, int32 x, int32 y, const Vec3d& scale) noexcept {
    const Vec3d sum = FormulaFace(grid, x, y, true, scale) + FormulaFace(grid, x, y, false, scale) +
                      FormulaFace(grid, x - 1, y - 1, true, scale) +
                      FormulaFace(grid, x - 1, y - 1, false, scale) +
                      FormulaFace(grid, x - 1, y, true, scale) +
                      FormulaFace(grid, x, y - 1, false, scale);
    return sum.NormalizedOr(Vec3d(0.0, 0.0, 0.0));
}

} // namespace

TEST(Terrain_SculptAmounts) {
    // 세기 1, 반경 2048, scale 100: 배율은 2048·128/100이다.
    CHECK(math::Abs(TerrainSculpt::StrengthScale(2048.0f, 100.0) - 2621.44f) < 0.01f);
    CHECK(math::Abs(TerrainSculpt::StrengthScale(2048.0f, -100.0) - 2621.44f) < 0.01f);
    CHECK(TerrainSculpt::StrengthScale(2048.0f, 0.0) == 0.0f);
    CHECK(math::Abs(TerrainSculpt::RaiseAmount(0.5f, 2048.0f, 100.0, 0.05) - 196.608f) < 0.01f);
    // 0.1초에서 멈춘다.
    CHECK(TerrainSculpt::RaiseAmount(1.0f, 2048.0f, 100.0, 5.0) ==
          TerrainSculpt::RaiseAmount(1.0f, 2048.0f, 100.0, TerrainSculpt::MaxSeconds));
    CHECK(TerrainSculpt::RaiseAmount(1.0f, 2048.0f, 100.0, -1.0) == 0.0f);
    CHECK(math::Abs(TerrainSculpt::NoiseAmount(1.0f, 2048.0f, 100.0) - 536.87f) < 0.01f);
    CHECK(TerrainSculpt::NoiseAmount(1.0f, 20000.0f, 100.0) == 25600.0f);
}

TEST(Terrain_SculptRaise) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 0, FormulaWholeRange);
    const float amounts[] = {0.25f, 1.0f, 37.5f, 30000.0f, 1.0e9f};
    for (const float amount : amounts) {
        const float step = math::Max(amount, 1.0f);
        const auto change = [&](float value) noexcept {
            return static_cast<int32>(
                math::Floor(math::Min(value * step, static_cast<float>(FormulaMaxHeight)) + 0.5f));
        };
        TerrainHeightGrid raised = SculptCopy(before);
        TerrainSculpt::Raise(brush, amount, false, raised);
        CHECK(SculptMatches(brush, before, raised, 0,
                            [&](int32, int32, float value, int32 height) noexcept {
                                return FormulaClamp(height + change(value));
                            }));
        TerrainHeightGrid lowered = SculptCopy(before);
        TerrainSculpt::Raise(brush, amount, true, lowered);
        CHECK(SculptMatches(brush, before, lowered, 0,
                            [&](int32, int32, float value, int32 height) noexcept {
                                return FormulaClamp(height - change(value));
                            }));
    }

    TerrainHeightGrid kept = SculptCopy(before);
    TerrainSculpt::Raise(brush, 0.0f, false, kept);
    CHECK(SculptSameGrid(kept, before));
}

TEST(Terrain_SculptClay) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 30000, 4000);
    const Vec3d scale(100.0, 150.0, 80.0);
    constexpr float Amount = 900.0f;
    // 붓 값을 곱한 평균 자리와 평균 법선이다.
    Vec3d point(0.0, 0.0, 0.0);
    Vec3d normal(0.0, 0.0, 0.0);
    double total = 0.0;
    for (int32 y = brush.bounds.min.y; y < brush.bounds.max.y; ++y) {
        for (int32 x = brush.bounds.min.x; x < brush.bounds.max.x; ++x) {
            const double value = static_cast<double>(brush.At(x, y));
            point += FormulaVertex(before, x, y, scale) * value;
            normal += FormulaNormal(before, x, y, scale) * value;
            total += value;
        }
    }

    point = point * (1.0 / total);
    normal = normal.NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    for (int32 direction = -1; direction <= 1; direction += 2) {
        const double unit = scale.z * FormulaHeightScale;
        const Vec3d moved = point + normal * (static_cast<double>(Amount) * unit * direction);
        TerrainHeightGrid clay = SculptCopy(before);
        REQUIRE(TerrainSculpt::RaiseClay(brush, Amount, direction < 0, scale, clay));
        CHECK(!SculptSameGrid(clay, before));
        CHECK(SculptMatches(
            brush, before, clay, 1, [&](int32 x, int32 y, float value, int32 height) noexcept {
                const double z =
                    moved.z - (normal.x * (static_cast<double>(x) * scale.x - moved.x) +
                               normal.y * (static_cast<double>(y) * scale.y - moved.y)) /
                                  normal.z;
                const float target = static_cast<float>(z / unit);
                const int32 painted = static_cast<int32>(
                    math::Floor(math::Clamp(FormulaLerp(static_cast<float>(height), target, value),
                                            0.0f, static_cast<float>(FormulaMaxHeight)) +
                                0.5f));
                return direction < 0 ? math::Min(painted, height) : math::Max(painted, height);
            }));
    }
}

// 양쪽으로 기운 평면은 평균 평면과 같으므로 아주 작게 밀면 그대로다. Y 기울기가 법선에 들지 않으면
// 평면이 눕고 한쪽이 크게 솟는다.
TEST(Terrain_SculptClayFollowsSlope) {
    const TerrainBrushValues brush = SculptRoundBrush();
    TerrainHeightGrid slope = SculptEmptyGrid();
    for (int32 y = slope.bounds.min.y; y < slope.bounds.max.y; ++y) {
        for (int32 x = slope.bounds.min.x; x < slope.bounds.max.x; ++x) {
            slope.At(x, y) = static_cast<uint16>(FormulaMiddle + 50 * x + 400 * y);
        }
    }

    TerrainHeightGrid clay = SculptCopy(slope);
    REQUIRE(TerrainSculpt::RaiseClay(brush, 0.001f, false, Vec3d(100.0, 100.0, 100.0), clay));
    CHECK(SculptMatches(brush, slope, clay, 1,
                        [](int32, int32, float, int32 height) noexcept { return height; }));
    // scale이 0이면 평면을 만들 수 없어 그대로다.
    REQUIRE(TerrainSculpt::RaiseClay(brush, 100.0f, false, Vec3d(100.0, 100.0, 0.0), clay));
    CHECK(SculptMatches(brush, slope, clay, 1,
                        [](int32, int32, float, int32 height) noexcept { return height; }));
}

TEST(Terrain_SculptErase) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 0, FormulaWholeRange);
    const float strengths[] = {0.0f, 0.3f, 1.0f, 4.0f};
    for (const float strength : strengths) {
        TerrainHeightGrid erased = SculptCopy(before);
        TerrainSculpt::Erase(brush, strength, erased);
        CHECK(SculptMatches(
            brush, before, erased, 0, [&](int32, int32, float value, int32 height) noexcept {
                const float amount = math::Clamp(value * strength, 0.0f, 1.0f);
                const float moved = FormulaLerp(static_cast<float>(height),
                                                static_cast<float>(FormulaMiddle), amount);
                return static_cast<int32>(height > FormulaMiddle ? math::Floor(moved)
                                                                 : math::Ceil(moved));
            }));
    }

    // 약한 세기로도 되풀이하면 끝까지 닿는다.
    TerrainHeightGrid worn = SculptRandomGrid(FormulaSeed, FormulaMiddle - 20, 40);
    for (uint32 pass = 0; pass < 400; ++pass) {
        TerrainSculpt::Erase(brush, 0.05f, worn);
    }

    CHECK(worn.At(6, 12) == FormulaMiddle);
}

// 상자의 평균은 네 방향으로 뒤집은 자리가 모두 붓 안인 샘플만 쓴다.
TEST(Terrain_SculptSmooth) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 0, FormulaWholeRange);
    const int32 radii[] = {0, 1, 4, 100};
    for (const int32 radius : radii) {
        TerrainHeightGrid smoothed = SculptCopy(before);
        REQUIRE(TerrainSculpt::Smooth(brush, 0.7f, radius, smoothed));
        CHECK(SculptMatches(
            brush, before, smoothed, 0, [&](int32 x, int32 y, float value, int32 height) noexcept {
                const IntRect& area = brush.bounds;
                const int32 reachX =
                    math::Min(radius, math::Min(x - area.min.x, area.max.x - x - 1));
                const int32 reachY =
                    math::Min(radius, math::Min(y - area.min.y, area.max.y - y - 1));
                int64 sum = 0;
                int64 count = 0;
                for (int32 dy = -reachY; dy <= reachY; ++dy) {
                    for (int32 dx = -reachX; dx <= reachX; ++dx) {
                        if (brush.At(x + dx, y + dy) > 0.0f && brush.At(x - dx, y + dy) > 0.0f &&
                            brush.At(x + dx, y - dy) > 0.0f && brush.At(x - dx, y - dy) > 0.0f) {
                            sum += before.At(x + dx, y + dy);
                            ++count;
                        }
                    }
                }

                return static_cast<int32>(FormulaLerp(
                    static_cast<float>(height), static_cast<float>(sum / count), value * 0.7f));
            }));
    }
}

// 저역 통과 필터를 정의대로 계산한 2차원 DFT와 비교한다.
TEST(Terrain_SculptSmoothDetail) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 20000, 20000);
    constexpr int32 Width = SculptGridWidth - 2;
    constexpr int32 Height = SculptGridHeight - 2;
    constexpr float Detail = 0.3f;
    const double reach =
        static_cast<double>(math::Min(Width, Height)) * (1.0 - static_cast<double>(Detail));
    // 필터는 순환 합성곱이다. 어긋남마다의 무게를 먼저 구한다.
    static double kernel[Height][Width];
    for (int32 dy = 0; dy < Height; ++dy) {
        for (int32 dx = 0; dx < Width; ++dx) {
            double sum = 0.0;
            for (int32 v = 0; v < Height; ++v) {
                const int32 fv = v < Height / 2 ? v : v - Height;
                for (int32 u = 0; u < Width; ++u) {
                    const int32 fu = u < Width / 2 ? u : u - Width;
                    const double squared = static_cast<double>(fu * fu + fv * fv);
                    const double angle =
                        math::TwoPi<double> * (static_cast<double>(u * dx) / Width +
                                               static_cast<double>(v * dy) / Height);
                    sum += math::Cos(angle) / (1.0 + squared / (reach * reach));
                }
            }

            kernel[dy][dx] = sum / static_cast<double>(Width * Height);
        }
    }

    TerrainHeightGrid smoothed = SculptCopy(before);
    REQUIRE(TerrainSculpt::SmoothDetail(brush, 1.0f, Detail, smoothed));
    CHECK(!SculptSameGrid(smoothed, before));
    CHECK(SculptMatches(
        brush, before, smoothed, 1, [&](int32 x, int32 y, float value, int32 height) noexcept {
            const int32 atX = x - before.bounds.min.x - 1;
            const int32 atY = y - before.bounds.min.y - 1;
            double filtered = 0.0;
            for (int32 fromY = 0; fromY < Height; ++fromY) {
                for (int32 fromX = 0; fromX < Width; ++fromX) {
                    filtered +=
                        static_cast<double>(before.At(before.bounds.min.x + 1 + fromX,
                                                      before.bounds.min.y + 1 + fromY)) *
                        kernel[(atY - fromY + Height) % Height][(atX - fromX + Width) % Width];
                }
            }

            return static_cast<int32>(
                FormulaLerp(static_cast<float>(height), static_cast<float>(filtered), value));
        }));
}

// 붓이 지형 끝을 한 줄만 덮어도 평평한 땅은 그대로다(평균은 줄지 않는다).
TEST(Terrain_SculptSmoothDetailOneLine) {
    constexpr uint16 Level = 40000;
    constexpr int32 Line = 5;
    constexpr int32 First = 2;
    constexpr int32 Last = 12;
    const IntRect lines[] = {IntRect(IntVec2(Line, First), IntVec2(Line + 1, Last)),
                             IntRect(IntVec2(First, Line), IntVec2(Last, Line + 1))};
    for (const IntRect& bounds : lines) {
        TerrainBrushValues brush;
        REQUIRE(brush.Reset(bounds));
        for (float& value : brush.values) {
            value = 1.0f;
        }

        TerrainHeightGrid grid;
        REQUIRE(grid.Reset(IntRect(IntVec2(bounds.min.x - 1, bounds.min.y - 1),
                                   IntVec2(bounds.max.x + 1, bounds.max.y + 1))));
        for (uint16& height : grid.heights) {
            height = Level;
        }

        REQUIRE(TerrainSculpt::SmoothDetail(brush, 1.0f, 0.3f, grid));
        for (const uint16 height : grid.heights) {
            // 결과를 내림하므로 하나 낮을 수 있다.
            CHECK(height == Level || height + 1 == Level);
        }
    }
}

// 기준값은 UE FNoiseParameter를 옮긴 계산에서 얻었다.
TEST(Terrain_SculptNoiseSamples) {
    struct Sample {
        int32 x;
        int32 y;
        float scale;
        float expected;
    };

    const Sample samples[] = {
        {5, 9, 128.0f, 0.05246764f},        {100, 37, 128.0f, -0.06415627f},
        {-100, 37, 128.0f, -0.06415627f},   {1000, -2500, 128.0f, -0.21235487f},
        {33000, 33010, 60.0f, 0.20708308f}, {3, 4, 7.5f, -0.1073263f},
        {255, 256, 3.0f, 0.23764837f},
    };
    for (const Sample& sample : samples) {
        const float value = TerrainSculpt::SampleNoise(sample.x, sample.y, sample.scale);
        CHECK(math::Abs(value - sample.expected) < 1.0e-5f);
    }

    CHECK(TerrainSculpt::SampleNoise(5, 9, 0.0f) == 0.0f);
}

TEST(Terrain_SculptNoiseModes) {
    const TerrainBrushValues brush = SculptRoundBrush();
    const TerrainHeightGrid before = SculptRandomGrid(FormulaSeed, 0, FormulaWholeRange);
    constexpr float Amount = 3000.0f;
    constexpr float Scale = 12.0f;
    struct Mode {
        TerrainNoiseMode mode;
        float shift;
    };

    const Mode modes[] = {{TerrainNoiseMode::Both, 0.0f},
                          {TerrainNoiseMode::Add, 1.0f},
                          {TerrainNoiseMode::Subtract, -1.0f}};
    for (const Mode& mode : modes) {
        TerrainHeightGrid noisy = SculptCopy(before);
        TerrainSculpt::AddNoise(brush, Amount, mode.mode, Scale, noisy);
        CHECK(!SculptSameGrid(noisy, before));
        CHECK(SculptMatches(
            brush, before, noisy, 1, [&](int32 x, int32 y, float value, int32 height) noexcept {
                const float sample = TerrainSculpt::SampleNoise(x, y, Scale) + mode.shift;
                return FormulaClamp(height + static_cast<int32>(sample * value * Amount));
            }));
    }
}

} // namespace rocks::test::terrain_sculpt::sculpt_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
