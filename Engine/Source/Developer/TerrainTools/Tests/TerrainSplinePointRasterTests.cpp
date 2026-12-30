// 점의 단면 래스터 시험이다(Docs/Design/Terrain 8.13.2절, 8.13.9절): 단면이 둘, 셋, 넷인 점의
// 높이와 칠을 손으로 구한 값과 대조, 한 정점을 두 번 칠하지 않음, 옵션 끔, 칸 경계.
#include "../Private/Spline/TerrainSplineRaster.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_spline_point_raster_tests_file {

namespace {

constexpr int32 PointSide = 17;
constexpr usize PointVertices = static_cast<usize>(PointSide) * PointSide;
constexpr uint16 PointNeutral = 32768;
constexpr uint16 PointRemaining = 0xFFFC;
constexpr uint8 PointRaise = TerrainAlphaCodec::FlagMax;
constexpr double PointMiddle = 8.0;
constexpr double PointHeight = 40000.0;
// 가운데에서 단면까지의 거리, 폭의 반, 감쇠의 폭이다.
constexpr double PointReach = 4.0;
constexpr double PointHalfWidth = 2.0;
constexpr double PointFalloff = 2.0;

const Vec3d PointCenter(PointMiddle, PointMiddle, PointHeight);

constexpr TerrainVertexRect PointWhole{IntVec2{0, 0}, IntVec2{PointSide - 1, PointSide - 1}};

usize PointIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * PointSide + static_cast<usize>(x);
}

// 가운데에서 direction(축 방향 단위)으로 나간, 밖을 보는 단면이다.
TerrainSplineCurvePoint PointSection(double directionX, double directionY,
                                     double height = PointHeight) noexcept {
    const Vec3d at(PointMiddle + directionX * PointReach, PointMiddle + directionY * PointReach,
                   height);
    const Vec3d right(-directionY, directionX, 0.0);
    TerrainSplineCurvePoint side;
    side.center = at;
    side.left = at - right * PointHalfWidth;
    side.right = at + right * PointHalfWidth;
    side.falloffLeft = at - right * (PointHalfWidth + PointFalloff);
    side.falloffRight = at + right * (PointHalfWidth + PointFalloff);
    // 칠은 높이의 반 폭이고 감쇠가 없다.
    side.layerLeft = at - right;
    side.layerRight = at + right;
    side.layerFalloffLeft = side.layerLeft;
    side.layerFalloffRight = side.layerRight;
    side.startEndFalloff = 1.0f;
    return side;
}

struct PointPlanes {
    PointPlanes() noexcept {
        for (usize vertex = 0; vertex < PointVertices; ++vertex) {
            heights[vertex] = PointNeutral;
            remaining[vertex] = PointRemaining;
        }
    }

    TerrainSplineHeightPlanes View() noexcept {
        return {Span<uint16>(heights), Span<uint16>(remaining), Span<uint8>(flags)};
    }

    bool IsUntouched(int32 x, int32 y) const noexcept {
        const usize vertex = PointIndex(x, y);
        return heights[vertex] == PointNeutral && remaining[vertex] == PointRemaining &&
               flags[vertex] == 0;
    }

    // 보간의 반올림으로 1까지 다를 수 있다.
    bool HasHeight(int32 x, int32 y, double height) const noexcept {
        return math::Abs(static_cast<double>(heights[PointIndex(x, y)]) - height) <= 1.0;
    }

    uint16 heights[PointVertices];
    uint16 remaining[PointVertices];
    uint8 flags[PointVertices] = {};
};

// 어디서나 값이 alpha에 0을 더하는 변조다: 칠한 자리는 across × along 그대로다.
TerrainSplineModulation PointPlainModulation() noexcept {
    TerrainSplineModulation modulation;
    modulation.size = IntVec2(1, 1);
    CHECK(modulation.samples.TryPushBack(modulation.bias));
    return modulation;
}

} // namespace

// 마주 보는 두 단면은 곧은 띠를 만든다: 폭 안은 점의 높이, 감쇠의 가운데는 반이다.
TEST(TerrainTools_SplinePointHeightsOfTwoSides) {
    const TerrainSplineCurvePoint sides[] = {PointSection(1.0, 0.0), PointSection(-1.0, 0.0)};
    PointPlanes planes;
    RasterizeTerrainSplinePointHeights(PointCenter, sides, true, false, PointWhole, planes.View());
    const double half = (PointHeight + PointNeutral) * 0.5;
    for (int32 y = 0; y < PointSide; ++y) {
        for (int32 x = 0; x < PointSide; ++x) {
            // 띠는 x 4–12, 폭 y 6–10, 감쇠 끝 y 4와 12다. 아래와 오른쪽 변은 들지 않는다.
            if (x < 4 || x >= 12 || y < 4 || y >= 12) {
                CHECK(planes.IsUntouched(x, y));
                continue;
            }

            CHECK(planes.flags[PointIndex(x, y)] == PointRaise);
            const uint16 left = planes.remaining[PointIndex(x, y)];
            if (y >= 6 && y <= 10) {
                CHECK(planes.HasHeight(x, y, PointHeight) && left == 0);
            } else if (y == 5 || y == 11) {
                CHECK(planes.HasHeight(x, y, half) && left > 32000 && left < 33500);
            } else {
                CHECK(planes.HasHeight(x, y, PointNeutral) && left == PointRemaining);
            }
        }
    }
}

// 단면의 높이가 다르면 가운데에서 단면까지 곧게 이어진다.
TEST(TerrainTools_SplinePointHeightsOfThreeSides) {
    const TerrainSplineCurvePoint sides[] = {PointSection(0.0, -1.0, 36000.0),
                                             PointSection(1.0, 0.0, 44000.0),
                                             PointSection(0.0, 1.0, 40000.0)};
    PointPlanes planes;
    RasterizeTerrainSplinePointHeights(PointCenter, sides, true, true, PointWhole, planes.View());
    // 가운데에서 동쪽 단면까지 넷으로 나눈 자리다.
    for (int32 step = 0; step < 4; ++step) {
        CHECK(planes.HasHeight(8 + step, 8, 40000.0 + 1000.0 * step));
        CHECK(planes.HasHeight(8, 8 + step, 40000.0));
        CHECK(planes.HasHeight(8, 8 - step, 40000.0 - 1000.0 * step));
    }

    // 남쪽 단면의 오른쪽 (10, 4)와 동쪽 단면의 왼쪽 (12, 6)을 잇는 변의 가운데가 (11, 5)다. 그
    // 안쪽 (10, 6)은 두 단면의 높이가 상쇄되는 자리다.
    CHECK(planes.HasHeight(10, 6, 40000.0));
    CHECK(planes.remaining[PointIndex(10, 6)] == 0);
    // 단면이 없는 서쪽은 북쪽 단면의 오른쪽과 남쪽 단면의 왼쪽을 잇는 변까지다.
    CHECK(planes.remaining[PointIndex(6, 8)] == 0);
    CHECK(planes.IsUntouched(3, 8));
}

// 네 단면의 삼각형들은 겹치거나 빠지지 않는다: 반만 섞는 값이 정점마다 한 번만 섞인다.
TEST(TerrainTools_SplinePointCoversEachVertexOnce) {
    TerrainSplineCurvePoint sides[] = {PointSection(0.0, -1.0), PointSection(1.0, 0.0),
                                       PointSection(0.0, 1.0), PointSection(-1.0, 0.0)};
    for (TerrainSplineCurvePoint& side : sides) {
        side.startEndFalloff = 0.5f;
    }

    PointPlanes planes;
    RasterizeTerrainSplinePointHeights(PointCenter, sides, true, false, PointWhole, planes.View());
    const double half = (PointHeight + PointNeutral) * 0.5;
    int32 covered = 0;
    for (int32 y = 0; y < PointSide; ++y) {
        for (int32 x = 0; x < PointSide; ++x) {
            const double fromX = math::Abs(static_cast<double>(x) - PointMiddle);
            const double fromY = math::Abs(static_cast<double>(y) - PointMiddle);
            // 모서리를 깎은 네모의 안이다. 변 위는 삼각형의 규칙에 맡긴다.
            if (fromX < PointReach && fromY < PointReach && fromX + fromY < 6.0) {
                CHECK(planes.HasHeight(x, y, half));
                ++covered;
            }
        }
    }

    CHECK(covered == 45);

    // 칠도 같다. 폭은 칠의 옆선을 따른다.
    const TerrainSplineModulation modulation = PointPlainModulation();
    uint8 weights[PointVertices] = {};
    RasterizeTerrainSplinePointWeights(PointCenter, sides, &modulation, IntVec2(), PointWhole,
                                       Span<uint8>(weights));
    int32 painted = 0;
    for (int32 y = 0; y < PointSide; ++y) {
        for (int32 x = 0; x < PointSide; ++x) {
            const double fromX = math::Abs(static_cast<double>(x) - PointMiddle);
            const double fromY = math::Abs(static_cast<double>(y) - PointMiddle);
            const uint8 weight = weights[PointIndex(x, y)];
            if (fromX < PointReach && fromY < PointReach && fromX + fromY < 5.0) {
                CHECK(weight == 127);
                ++painted;
            } else if (fromX + fromY > 5.0) {
                CHECK(weight == 0);
            }
        }
    }

    CHECK(painted == 37);
}

// 단면이 하나면 땅을 바꾸지 않는다. 높이는 두 옵션을 모두 끄면 그대로다.
TEST(TerrainTools_SplinePointNeedsSidesAndOptions) {
    const TerrainSplineCurvePoint sides[] = {PointSection(1.0, 0.0), PointSection(-1.0, 0.0)};
    const auto isUntouched = [](const PointPlanes& planes) noexcept {
        for (int32 y = 0; y < PointSide; ++y) {
            for (int32 x = 0; x < PointSide; ++x) {
                if (!planes.IsUntouched(x, y)) {
                    return false;
                }
            }
        }

        return true;
    };
    const Span<const TerrainSplineCurvePoint> both(sides);
    PointPlanes planes;
    RasterizeTerrainSplinePointHeights(PointCenter, {}, true, true, PointWhole, planes.View());
    RasterizeTerrainSplinePointHeights(PointCenter, both.Left(1), true, true, PointWhole,
                                       planes.View());
    RasterizeTerrainSplinePointHeights(PointCenter, both, false, false, PointWhole, planes.View());
    CHECK(isUntouched(planes));
    uint8 weights[PointVertices] = {};
    RasterizeTerrainSplinePointWeights(PointCenter, both.Left(1), nullptr, IntVec2(), PointWhole,
                                       Span<uint8>(weights));
    CHECK(weights[PointIndex(8, 8)] == 0);
    RasterizeTerrainSplinePointWeights(PointCenter, both, nullptr, IntVec2(), PointWhole,
                                       Span<uint8>(weights));
    CHECK(weights[PointIndex(8, 8)] == 255);
    RasterizeTerrainSplinePointHeights(PointCenter, both, false, true, PointWhole, planes.View());
    CHECK(planes.flags[PointIndex(8, 8)] == TerrainAlphaCodec::FlagMin);
}

// 사각형을 나눠 칠해도 통째로 칠한 것과 같다.
TEST(TerrainTools_SplinePointRasterAgreesAtBorders) {
    // 비스듬히 놓은 네 단면이다.
    TerrainSplineCurvePoint sides[] = {
        PointSection(0.1, -1.0, 35123.0), PointSection(1.0, 0.2, 44321.0),
        PointSection(-0.3, 0.9, 40555.0), PointSection(-1.1, -0.1, 30000.0)};
    const Vec3d center(8.3, 7.6, 39876.5);
    PointPlanes whole;
    uint8 wholeWeights[PointVertices] = {};
    RasterizeTerrainSplinePointHeights(center, sides, true, true, PointWhole, whole.View());
    RasterizeTerrainSplinePointWeights(center, sides, nullptr, IntVec2(), PointWhole,
                                       Span<uint8>(wholeWeights));
    constexpr int32 Border = 7;
    const TerrainVertexRect rects[] = {
        {IntVec2{0, 0}, IntVec2{Border, Border}},
        {IntVec2{Border, 0}, IntVec2{PointSide - 1, Border}},
        {IntVec2{0, Border}, IntVec2{Border, PointSide - 1}},
        {IntVec2{Border, Border}, IntVec2{PointSide - 1, PointSide - 1}}};
    for (const TerrainVertexRect& rect : rects) {
        const usize columns = static_cast<usize>(rect.max.x - rect.min.x + 1);
        const usize count = columns * static_cast<usize>(rect.max.y - rect.min.y + 1);
        PointPlanes part;
        uint8 weights[PointVertices] = {};
        RasterizeTerrainSplinePointHeights(center, sides, true, true, rect,
                                           {Span<uint16>(part.heights).Left(count),
                                            Span<uint16>(part.remaining).Left(count),
                                            Span<uint8>(part.flags).Left(count)});
        RasterizeTerrainSplinePointWeights(center, sides, nullptr, IntVec2(), rect,
                                           Span<uint8>(weights).Left(count));
        for (int32 y = rect.min.y; y <= rect.max.y; ++y) {
            for (int32 x = rect.min.x; x <= rect.max.x; ++x) {
                const usize at = static_cast<usize>(y - rect.min.y) * columns +
                                 static_cast<usize>(x - rect.min.x);
                const usize expected = PointIndex(x, y);
                CHECK(part.heights[at] == whole.heights[expected]);
                CHECK(part.remaining[at] == whole.remaining[expected]);
                CHECK(part.flags[at] == whole.flags[expected]);
                CHECK(weights[at] == wholeWeights[expected]);
            }
        }
    }
}

} // namespace rocks::test::terrain_spline_point_raster_tests_file
