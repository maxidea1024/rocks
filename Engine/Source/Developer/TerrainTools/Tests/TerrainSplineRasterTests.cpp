// spline 래스터 시험이다(Docs/Design/Terrain 8.12.3절, 8.12.8절): 삼각형의 정점 집합과 값, segment
// 하나의 높이, 남은 alpha, 마커, 바로 섞기, weight, 겹친 segment의 순서, 변조, component 경계.
#include "../Private/Spline/TerrainSplineRaster.h"
#include "../Private/Spline/TerrainTriangleRaster.h"

#include <Base/InitializerList.h>
#include <Core/Math/Transform.h>
#include <Platform/PlatformMath.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_spline_raster_tests_file {

namespace {

constexpr int32 RasterSide = 9;
constexpr usize RasterVertices = static_cast<usize>(RasterSide) * RasterSide;
constexpr uint16 RasterNeutral = 32768;
constexpr uint16 RasterRemaining = 0xFFFC;
constexpr uint8 RasterBoth = TerrainAlphaCodec::FlagMin | TerrainAlphaCodec::FlagMax;

constexpr TerrainVertexRect RasterWhole{IntVec2{0, 0}, IntVec2{RasterSide - 1, RasterSide - 1}};

usize RasterIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * RasterSide + static_cast<usize>(x);
}

// 정점마다 불린 횟수와 마지막 값이다.
struct RasterHits {
    void operator()(int32 x, int32 y, const Vec3d& value) noexcept {
        ++count[RasterIndex(x, y)];
        values[RasterIndex(x, y)] = value;
    }

    int32 count[RasterVertices] = {};
    Vec3d values[RasterVertices] = {};
};

TerrainRasterVertex RasterVertexAt(float x, float y) noexcept {
    // 값은 자리의 일차식이라 안의 어디서나 바로 알 수 있다.
    return {Vec2(x, y), Vec3d(static_cast<double>(x), static_cast<double>(y),
                              static_cast<double>(x + 2.0f * y))};
}

// y = 4를 따라 x가 0에서 8로 가는 곧은 띠다: 폭 y 3–5, 감쇠 끝 y 1과 7.
struct RasterStrip {
    explicit RasterStrip(double height, float firstFalloff = 1.0f) noexcept {
        for (int32 index = 0; index < 2; ++index) {
            const double x = static_cast<double>(index * (RasterSide - 1));
            TerrainSplineCurvePoint& point = points[index];
            point.center = Vec3d(x, 4.0, height);
            point.left = Vec3d(x, 3.0, height);
            point.right = Vec3d(x, 5.0, height);
            point.falloffLeft = Vec3d(x, 1.0, height);
            point.falloffRight = Vec3d(x, 7.0, height);
            point.layerLeft = point.left;
            point.layerRight = point.right;
            point.layerFalloffLeft = point.falloffLeft;
            point.layerFalloffRight = point.falloffRight;
        }

        points[0].startEndFalloff = firstFalloff;
    }

    Span<const TerrainSplineCurvePoint> View() const noexcept {
        return Span<const TerrainSplineCurvePoint>(points);
    }

    TerrainSplineCurvePoint points[2];
};

struct RasterPlanes {
    RasterPlanes() noexcept {
        for (usize vertex = 0; vertex < RasterVertices; ++vertex) {
            heights[vertex] = RasterNeutral;
            remaining[vertex] = RasterRemaining;
        }
    }

    TerrainSplineHeightPlanes View() noexcept {
        return {Span<uint16>(heights), Span<uint16>(remaining), Span<uint8>(flags)};
    }

    bool Is(int32 x, int32 y, uint16 height, uint16 left, uint8 flag) const noexcept {
        const usize vertex = RasterIndex(x, y);
        return heights[vertex] == height && remaining[vertex] == left && flags[vertex] == flag;
    }

    uint16 heights[RasterVertices];
    uint16 remaining[RasterVertices];
    uint8 flags[RasterVertices] = {};
};

// 왼쪽 열이 0, 오른쪽 열이 1인 2 × 2 텍스처다.
TerrainSplineModulation RasterModulation() noexcept {
    TerrainSplineModulation modulation;
    modulation.size = IntVec2(2, 2);
    for (int32 index = 0; index < 4; ++index) {
        CHECK(modulation.samples.TryPushBack(static_cast<float>(index % 2)));
    }

    return modulation;
}

} // namespace

// 대각선으로 나눈 네모의 정점은 두 삼각형 가운데 하나만 칠한다. 아래와 오른쪽 변은 들지 않는다.
TEST(TerrainTools_SplineTriangleCoversEachVertexOnce) {
    RasterHits hits;
    const TerrainRasterVertex a = RasterVertexAt(1.0f, 1.0f);
    const TerrainRasterVertex b = RasterVertexAt(5.0f, 1.0f);
    const TerrainRasterVertex c = RasterVertexAt(1.0f, 5.0f);
    const TerrainRasterVertex d = RasterVertexAt(5.0f, 5.0f);
    RasterizeTerrainTriangle(a, b, c, RasterWhole, hits);
    RasterizeTerrainTriangle(b, c, d, RasterWhole, hits);
    for (int32 y = 0; y < RasterSide; ++y) {
        for (int32 x = 0; x < RasterSide; ++x) {
            const bool isInside = x >= 1 && x < 5 && y >= 1 && y < 5;
            CHECK(hits.count[RasterIndex(x, y)] == (isInside ? 1 : 0));
            if (isInside) {
                const Vec3d expected(x, y, x + 2 * y);
                CHECK((hits.values[RasterIndex(x, y)] - expected).Length() < 1.0e-5);
            }
        }
    }
}

// 비스듬한 부채꼴에서도 겹치거나 빠지는 정점이 없다. 꼭짓점의 순서는 결과를 바꾸지 않는다.
TEST(TerrainTools_SplineTriangleFanHasNoGaps) {
    const TerrainRasterVertex center = RasterVertexAt(3.7f, 4.2f);
    const TerrainRasterVertex ring[] = {RasterVertexAt(0.3f, 0.6f), RasterVertexAt(7.4f, 0.2f),
                                        RasterVertexAt(7.8f, 7.6f), RasterVertexAt(0.4f, 7.1f)};
    RasterHits hits;
    RasterHits turned;
    for (usize index = 0; index < 4; ++index) {
        const TerrainRasterVertex& next = ring[(index + 1) % 4];
        RasterizeTerrainTriangle(center, ring[index], next, RasterWhole, hits);
        RasterizeTerrainTriangle(next, center, ring[index], RasterWhole, turned);
    }

    for (int32 y = 0; y < RasterSide; ++y) {
        for (int32 x = 0; x < RasterSide; ++x) {
            const usize vertex = RasterIndex(x, y);
            const bool isInside = x >= 1 && x <= 7 && y >= 1 && y <= 7;
            // 가운데 7 × 7은 모두 네모 안이다.
            CHECK(hits.count[vertex] <= 1);
            CHECK(!isInside || hits.count[vertex] == 1);
            CHECK(turned.count[vertex] == hits.count[vertex]);
        }
    }
}

// 자르는 범위는 정점의 값을 바꾸지 않고 밖을 부르지 않는다. 유한하지 않은 꼭짓점도 밖을 부르지
// 않는다.
TEST(TerrainTools_SplineTriangleClip) {
    const TerrainRasterVertex a = RasterVertexAt(0.3f, 0.6f);
    const TerrainRasterVertex b = RasterVertexAt(7.4f, 2.2f);
    const TerrainRasterVertex c = RasterVertexAt(2.8f, 7.6f);
    RasterHits whole;
    RasterHits part;
    const TerrainVertexRect clip{IntVec2{3, 2}, IntVec2{4, 5}};
    RasterizeTerrainTriangle(a, b, c, RasterWhole, whole);
    RasterizeTerrainTriangle(a, b, c, clip, part);
    for (int32 y = 0; y < RasterSide; ++y) {
        for (int32 x = 0; x < RasterSide; ++x) {
            const usize vertex = RasterIndex(x, y);
            const bool isInside = x >= 3 && x <= 4 && y >= 2 && y <= 5;
            CHECK(part.count[vertex] == (isInside ? whole.count[vertex] : 0));
            CHECK(!isInside || part.values[vertex] == whole.values[vertex]);
        }
    }

    const float strange[] = {platform::PlatformMath::QuietNaN<float>(),
                             platform::PlatformMath::Infinity<float>(),
                             -platform::PlatformMath::Infinity<float>()};
    auto inside = [&clip](int32 x, int32 y, const Vec3d&) noexcept {
        CHECK(x >= clip.min.x && x <= clip.max.x && y >= clip.min.y && y <= clip.max.y);
    };
    for (const float value : strange) {
        RasterizeTerrainTriangle(RasterVertexAt(value, 0.6f), b, c, clip, inside);
        RasterizeTerrainTriangle(a, RasterVertexAt(7.4f, value), c, clip, inside);
        RasterizeTerrainTriangle(a, b, RasterVertexAt(value, value), clip, inside);
    }
}

// segment 하나: 폭 안은 목표 높이, 감쇠의 가운데는 반, 감쇠 끝은 그대로지만 마커가 있다.
TEST(TerrainTools_SplineHeightsOfOneSegment) {
    RasterPlanes planes;
    RasterizeTerrainSplineHeights(RasterStrip(40000.0).View(), true, false, RasterWhole,
                                  planes.View());
    constexpr uint8 Raise = TerrainAlphaCodec::FlagMax;
    for (int32 x = 0; x < RasterSide - 1; ++x) {
        CHECK(planes.Is(x, 0, RasterNeutral, RasterRemaining, 0));
        CHECK(planes.Is(x, 1, RasterNeutral, RasterRemaining, Raise));
        CHECK(planes.Is(x, 2, 36384, 32764, Raise));
        CHECK(planes.Is(x, 3, 40000, 0, Raise));
        CHECK(planes.Is(x, 4, 40000, 0, Raise));
        CHECK(planes.Is(x, 5, 40000, 0, Raise));
        CHECK(planes.Is(x, 6, 36384, 32764, Raise));
        CHECK(planes.Is(x, 7, RasterNeutral, RasterRemaining, 0));
    }

    // 끝 변의 정점은 들지 않는다.
    CHECK(planes.Is(RasterSide - 1, 4, RasterNeutral, RasterRemaining, 0));
}

// 끝 감쇠는 옆 감쇠에 곱한다: 처음 끝에서 0이면 가운데(x = 4)는 반이다.
TEST(TerrainTools_SplineHeightsEndFalloff) {
    RasterPlanes planes;
    RasterizeTerrainSplineHeights(RasterStrip(40000.0, 0.0f).View(), true, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(0, 4, RasterNeutral, RasterRemaining, RasterBoth));
    CHECK(planes.Is(4, 4, 36384, 32764, RasterBoth));
    CHECK(planes.Is(4, 2, 34576, 49148, RasterBoth));
}

// 겹친 자리는 뒤 segment가 앞 결과 위에 섞고 마커를 더한다. 올리지도 내리지도 않으면 그대로다.
TEST(TerrainTools_SplineHeightsOverlapInOrder) {
    RasterPlanes planes;
    RasterizeTerrainSplineHeights(RasterStrip(40000.0).View(), true, false, RasterWhole,
                                  planes.View());
    RasterizeTerrainSplineHeights(RasterStrip(20000.0).View(), false, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 20000, 0, RasterBoth));
    CHECK(planes.Is(3, 2, 28192, 16380, RasterBoth));
    RasterizeTerrainSplineHeights(RasterStrip(60000.0).View(), false, false, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 20000, 0, RasterBoth));
    CHECK(planes.Is(3, 2, 28192, 16380, RasterBoth));
}

// 지형의 높이 범위 밖은 자른다.
TEST(TerrainTools_SplineHeightsClampToRange) {
    RasterPlanes planes;
    RasterizeTerrainSplineHeights(RasterStrip(90000.0).View(), true, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 65535, 0, RasterBoth));
    RasterizeTerrainSplineHeights(RasterStrip(-5000.0).View(), true, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 0, 0, RasterBoth));
}

// 유한하지 않은 자리와 높이는 아무것도 바꾸지 않는다. float에 담지 못할 높이는 끝 값이다.
TEST(TerrainTools_SplineRasterSkipsNonFinite) {
    const double bad = platform::PlatformMath::QuietNaN<double>();
    RasterStrip lost(40000.0);
    lost.points[1].left.x = bad;
    lost.points[1].right.x = bad;
    lost.points[1].falloffLeft.x = bad;
    lost.points[1].falloffRight.x = bad;
    lost.points[1].layerLeft.x = bad;
    lost.points[1].layerRight.x = bad;
    lost.points[1].layerFalloffLeft.x = bad;
    lost.points[1].layerFalloffRight.x = bad;
    const TerrainSplineModulation modulation = RasterModulation();
    RasterPlanes planes;
    uint8 weights[RasterVertices] = {};
    RasterizeTerrainSplineHeights(lost.View(), true, true, RasterWhole, planes.View());
    RasterizeTerrainSplineHeights(RasterStrip(bad).View(), true, true, RasterWhole, planes.View());
    RasterizeTerrainSplineWeights(lost.View(), nullptr, IntVec2(), RasterWhole,
                                  Span<uint8>(weights));
    RasterizeTerrainSplineWeights(lost.View(), &modulation, IntVec2(), RasterWhole,
                                  Span<uint8>(weights));
    for (usize vertex = 0; vertex < RasterVertices; ++vertex) {
        CHECK(planes.heights[vertex] == RasterNeutral && planes.flags[vertex] == 0);
        CHECK(planes.remaining[vertex] == RasterRemaining && weights[vertex] == 0);
    }

    RasterizeTerrainSplineHeights(RasterStrip(1.0e300).View(), true, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 65535, 0, RasterBoth));
    RasterizeTerrainSplineHeights(RasterStrip(-1.0e300).View(), true, true, RasterWhole,
                                  planes.View());
    CHECK(planes.Is(3, 4, 0, 0, RasterBoth));
}

// 바로 섞기: 폭 안은 곡선 높이, 감쇠의 가운데는 반이다. 다시 섞으면 남은 만큼 더 다가간다.
TEST(TerrainTools_SplineBlendHeights) {
    RasterPlanes planes;
    const RasterStrip strip(40000.0);
    BlendTerrainSplineHeights(strip.View(), true, true, RasterWhole, Span<uint16>(planes.heights));
    for (int32 x = 0; x < RasterSide - 1; ++x) {
        CHECK(planes.heights[RasterIndex(x, 1)] == RasterNeutral);
        CHECK(planes.heights[RasterIndex(x, 2)] == 36384);
        CHECK(planes.heights[RasterIndex(x, 3)] == 40000);
        CHECK(planes.heights[RasterIndex(x, 5)] == 40000);
        CHECK(planes.heights[RasterIndex(x, 6)] == 36384);
        CHECK(planes.heights[RasterIndex(x, 7)] == RasterNeutral);
    }

    CHECK(planes.heights[RasterIndex(RasterSide - 1, 4)] == RasterNeutral);
    BlendTerrainSplineHeights(strip.View(), true, true, RasterWhole, Span<uint16>(planes.heights));
    CHECK(planes.heights[RasterIndex(3, 2)] == 38192);
    CHECK(planes.heights[RasterIndex(3, 4)] == 40000);

    // 끝 감쇠는 옆 감쇠에 곱한다.
    RasterPlanes faded;
    BlendTerrainSplineHeights(RasterStrip(40000.0, 0.0f).View(), true, true, RasterWhole,
                              Span<uint16>(faded.heights));
    CHECK(faded.heights[RasterIndex(0, 4)] == RasterNeutral);
    CHECK(faded.heights[RasterIndex(4, 4)] == 36384);
    CHECK(faded.heights[RasterIndex(4, 2)] == 34576);
}

// 올림은 커질 때만, 내림은 작아질 때만 들어간다. 둘 다 아니면 그대로다.
TEST(TerrainTools_SplineBlendRaisesAndLowers) {
    struct Case {
        double height;
        bool raises;
        bool lowers;
        uint16 center;
        uint16 side;
    };

    const Case cases[] = {
        {40000.0, true, false, 40000, 36384},
        {40000.0, false, true, RasterNeutral, RasterNeutral},
        {20000.0, true, false, RasterNeutral, RasterNeutral},
        {20000.0, false, true, 20000, 26384},
        {20000.0, true, true, 20000, 26384},
        {40000.0, false, false, RasterNeutral, RasterNeutral},
    };
    for (const Case& used : cases) {
        RasterPlanes planes;
        BlendTerrainSplineHeights(RasterStrip(used.height).View(), used.raises, used.lowers,
                                  RasterWhole, Span<uint16>(planes.heights));
        CHECK(planes.heights[RasterIndex(3, 4)] == used.center);
        CHECK(planes.heights[RasterIndex(3, 2)] == used.side);
    }
}

// 범위 밖의 높이는 섞은 뒤에 자른다: 감쇠의 가운데는 자르기 전의 높이에서 나온다. 유한하지 않은
// 점은 아무것도 바꾸지 않는다.
TEST(TerrainTools_SplineBlendRange) {
    RasterPlanes planes;
    BlendTerrainSplineHeights(RasterStrip(90000.0).View(), true, true, RasterWhole,
                              Span<uint16>(planes.heights));
    CHECK(planes.heights[RasterIndex(3, 4)] == 65535);
    CHECK(planes.heights[RasterIndex(3, 2)] == 61384);
    BlendTerrainSplineHeights(RasterStrip(-1.0e300).View(), true, true, RasterWhole,
                              Span<uint16>(planes.heights));
    CHECK(planes.heights[RasterIndex(3, 4)] == 0);
    BlendTerrainSplineHeights(RasterStrip(1.0e300).View(), true, true, RasterWhole,
                              Span<uint16>(planes.heights));
    CHECK(planes.heights[RasterIndex(3, 4)] == 65535);

    const double bad = platform::PlatformMath::QuietNaN<double>();
    RasterStrip lost(40000.0);
    lost.points[1].left.x = bad;
    lost.points[1].right.x = bad;
    lost.points[1].falloffLeft.x = bad;
    lost.points[1].falloffRight.x = bad;
    RasterPlanes kept;
    BlendTerrainSplineHeights(lost.View(), true, true, RasterWhole, Span<uint16>(kept.heights));
    BlendTerrainSplineHeights(RasterStrip(bad).View(), true, true, RasterWhole,
                              Span<uint16>(kept.heights));
    for (const uint16 height : kept.heights) {
        CHECK(height == RasterNeutral);
    }
}

// weight는 255로 가는 섞기다. 두 번 칠하면 남은 만큼 다시 섞는다.
TEST(TerrainTools_SplineWeightsOfOneSegment) {
    uint8 weights[RasterVertices] = {};
    const RasterStrip strip(40000.0);
    RasterizeTerrainSplineWeights(strip.View(), nullptr, IntVec2(), RasterWhole,
                                  Span<uint8>(weights));
    CHECK(weights[RasterIndex(3, 1)] == 0);
    CHECK(weights[RasterIndex(3, 2)] == 127);
    CHECK(weights[RasterIndex(3, 4)] == 255);
    RasterizeTerrainSplineWeights(strip.View(), nullptr, IntVec2(), RasterWhole,
                                  Span<uint8>(weights));
    CHECK(weights[RasterIndex(3, 1)] == 0);
    CHECK(weights[RasterIndex(3, 2)] == 191);
    CHECK(weights[RasterIndex(3, 4)] == 255);
}

// 변조는 코사인을 쓰지 않은 감쇠에 텍스처 값을 더하고, 텍스처는 지형의 최소 정점에서 시작한다.
TEST(TerrainTools_SplineWeightsModulation) {
    const TerrainSplineModulation modulation = RasterModulation();
    REQUIRE(modulation.IsValid());
    const RasterStrip strip(40000.0);
    uint8 weights[RasterVertices] = {};
    RasterizeTerrainSplineWeights(strip.View(), &modulation, IntVec2(), RasterWhole,
                                  Span<uint8>(weights));
    CHECK(weights[RasterIndex(2, 2)] == 0);
    CHECK(weights[RasterIndex(3, 2)] == 255);
    CHECK(weights[RasterIndex(2, 4)] == 127);
    CHECK(weights[RasterIndex(3, 4)] == 255);

    uint8 shifted[RasterVertices] = {};
    RasterizeTerrainSplineWeights(strip.View(), &modulation, IntVec2(-1, 0), RasterWhole,
                                  Span<uint8>(shifted));
    CHECK(shifted[RasterIndex(2, 2)] == 255);
    CHECK(shifted[RasterIndex(3, 2)] == 0);
}

// 이웃 네 점의 쌍선형이고, 마지막 열은 처음 열로 돌지 않는다. tiling이 0에 가까우면 쓸 수 없다.
TEST(TerrainTools_SplineModulationSamples) {
    TerrainSplineModulation modulation = RasterModulation();
    CHECK(modulation.Modulate(0.25f, IntVec2(0, 0)) == 0.0f);
    CHECK(modulation.Modulate(0.25f, IntVec2(1, 0)) == 0.75f);
    CHECK(modulation.Modulate(0.25f, IntVec2(2, 0)) == 0.0f);
    // 텍스처 하나가 정점 넷을 덮는다: 0, 0.5, 1, 1.5번째 자리.
    modulation.tiling = 0.5f;
    CHECK(modulation.Modulate(0.25f, IntVec2(1, 0)) == 0.25f);
    CHECK(modulation.Modulate(0.25f, IntVec2(2, 0)) == 0.75f);
    CHECK(modulation.Modulate(0.25f, IntVec2(3, 0)) == 0.75f);
    modulation.bias = 0.0f;
    modulation.scale = 0.5f;
    CHECK(modulation.Modulate(0.25f, IntVec2(1, 0)) == 0.5f);
    CHECK(modulation.Modulate(0.75f, IntVec2(3, 0)) == 1.0f);

    CHECK(!modulation.HasBadTiling());
    modulation.tiling = 0.0f;
    CHECK(modulation.HasBadTiling());
    modulation.samples.Clear();
    CHECK(!modulation.IsValid());
}

// 이웃한 두 component가 나눠 갖는 정점은 두 쪽에서 같은 값이다.
TEST(TerrainTools_SplineRasterAgreesAtBorders) {
    RasterStrip strip(41234.5, 0.3f);
    // 비스듬히 놓아 경계의 정점이 삼각형 안쪽에 들게 한다.
    const auto lift = [](Vec3d& position) noexcept {
        position.y += position.x * 0.17;
        position.z += position.x * 311.0;
    };
    for (Vec3d TerrainSplineCurvePoint::* const side :
         {&TerrainSplineCurvePoint::left, &TerrainSplineCurvePoint::right,
          &TerrainSplineCurvePoint::falloffLeft, &TerrainSplineCurvePoint::falloffRight,
          &TerrainSplineCurvePoint::layerLeft, &TerrainSplineCurvePoint::layerRight,
          &TerrainSplineCurvePoint::layerFalloffLeft,
          &TerrainSplineCurvePoint::layerFalloffRight}) {
        lift(strip.points[1].*side);
    }

    constexpr int32 Border = 4;
    constexpr int32 Columns = Border + 1;
    constexpr usize PartVertices = static_cast<usize>(Columns) * RasterSide;
    const TerrainVertexRect rects[] = {{IntVec2{0, 0}, IntVec2{Border, RasterSide - 1}},
                                       {IntVec2{Border, 0}, IntVec2{2 * Border, RasterSide - 1}}};
    uint16 heights[2][PartVertices];
    uint16 remaining[2][PartVertices];
    uint16 blended[2][PartVertices];
    uint8 flags[2][PartVertices] = {};
    uint8 weights[2][PartVertices] = {};
    for (usize part = 0; part < 2; ++part) {
        for (usize vertex = 0; vertex < PartVertices; ++vertex) {
            heights[part][vertex] = RasterNeutral;
            remaining[part][vertex] = RasterRemaining;
            blended[part][vertex] = RasterNeutral;
        }

        RasterizeTerrainSplineHeights(
            strip.View(), true, true, rects[part],
            {Span<uint16>(heights[part]), Span<uint16>(remaining[part]), Span<uint8>(flags[part])});
        RasterizeTerrainSplineWeights(strip.View(), nullptr, IntVec2(), rects[part],
                                      Span<uint8>(weights[part]));
        BlendTerrainSplineHeights(strip.View(), true, true, rects[part],
                                  Span<uint16>(blended[part]));
    }

    usize touched = 0;
    for (usize row = 0; row < RasterSide; ++row) {
        const usize last = row * Columns + Border;
        const usize first = row * Columns;
        CHECK(heights[0][last] == heights[1][first]);
        CHECK(remaining[0][last] == remaining[1][first]);
        CHECK(flags[0][last] == flags[1][first]);
        CHECK(weights[0][last] == weights[1][first]);
        CHECK(blended[0][last] == blended[1][first]);
        touched += flags[0][last] != 0 ? 1u : 0u;
    }

    CHECK(touched >= 5);
}

// 지형 좌표로 옮기면 높이가 16 bit 단위가 된다. 자르지 않는다.
TEST(TerrainTools_SplinePointsMoveToTerrain) {
    RasterStrip strip(1.0);
    Transform transform;
    transform.translation = Vec3d(10.0, 20.0, 2.0);
    MoveTerrainSplinePoints(Span<TerrainSplineCurvePoint>(strip.points), transform.ToMatrix());
    CHECK(strip.points[1].center == Vec3d(18.0, 24.0, 33152.0));
    CHECK(strip.points[1].layerFalloffRight == Vec3d(18.0, 27.0, 33152.0));
}

} // namespace rocks::test::terrain_spline_raster_tests_file
