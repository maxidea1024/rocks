#include "TerrainSplineRaster.h"
#include "TerrainTriangleRaster.h"

#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Spline/TerrainSplineModulation.h>

// spline segment의 래스터다(Docs/Design/Terrain 8.12.3절). 식과 자료형의 순서는 UE
// LandscapeSplineRaster.cpp의 두 raster policy 그대로다.
namespace rocks {

namespace {

constexpr float SplineFullWeight = 255.0f;
constexpr uint16 SplineRemainingMask = 0xFFFC;

// 감쇠의 옆 값과 끝 값을 코사인으로 바꾼다. 1 이상이면 감쇠가 없다.
float SplineCosineFalloff(double value) noexcept {
    return static_cast<float>(
        value >= 1.0 ? 1.0 : 0.5 - 0.5 * math::Cos(value * static_cast<double>(math::Pi<float>)));
}

// 옆선 넷이다. 높이와 칠이 같은 삼각형을 다른 옆선으로 그린다.
struct SplineSides {
    Vec3d TerrainSplineCurvePoint::* left;
    Vec3d TerrainSplineCurvePoint::* right;
    Vec3d TerrainSplineCurvePoint::* falloffLeft;
    Vec3d TerrainSplineCurvePoint::* falloffRight;
};

// 옆선의 꼭짓점이다. 값은 (옆, 끝, 옆선의 z)다.
TerrainRasterVertex SplineVertex(const TerrainSplineCurvePoint& point,
                                 Vec3d TerrainSplineCurvePoint::* side, double across) noexcept {
    const Vec3d& position = point.*side;
    return TerrainRasterVertex{Vec2(static_cast<float>(position.x), static_cast<float>(position.y)),
                               Vec3d(across, point.startEndFalloff, position.z)};
}

// 점의 이웃한 두 단면마다 삼각형 넷이다: 가운데에서 앞 단면의 오른쪽과 뒤 단면의 왼쪽, 가운데에서
// 뒤 단면의 두 쪽, 그리고 앞의 오른쪽과 뒤의 왼쪽 사이의 감쇠 둘. 마지막 다음은 처음이다.
template <class Pixel>
void RasterizeSplinePointTriangles(const Vec3d& center, Span<const TerrainSplineCurvePoint> points,
                                   const SplineSides& sides, const TerrainVertexRect& rect,
                                   Pixel& pixel) noexcept {
    const TerrainRasterVertex middle{
        Vec2(static_cast<float>(center.x), static_cast<float>(center.y)),
        Vec3d(1.0, points[0].startEndFalloff, center.z)};
    for (usize index = 0; index < points.Size(); ++index) {
        const TerrainSplineCurvePoint& from = points[index == 0 ? points.Size() - 1 : index - 1];
        const TerrainSplineCurvePoint& to = points[index];
        const TerrainRasterVertex right0 = SplineVertex(from, sides.right, 1.0);
        const TerrainRasterVertex left1 = SplineVertex(to, sides.left, 1.0);
        const TerrainRasterVertex right1 = SplineVertex(to, sides.right, 1.0);
        RasterizeTerrainTriangle(middle, right0, left1, rect, pixel);
        RasterizeTerrainTriangle(middle, left1, right1, rect, pixel);

        const TerrainRasterVertex falloffRight0 = SplineVertex(from, sides.falloffRight, 0.0);
        const TerrainRasterVertex falloffLeft1 = SplineVertex(to, sides.falloffLeft, 0.0);
        RasterizeTerrainTriangle(right0, falloffRight0, left1, rect, pixel);
        RasterizeTerrainTriangle(falloffRight0, left1, falloffLeft1, rect, pixel);
    }
}

// 이웃한 두 점마다 삼각형 여섯이다: 가운데 둘, 왼쪽 감쇠 둘, 오른쪽 감쇠 둘. 값은 (옆, 끝, 옆선의
// z)다.
template <class Pixel>
void RasterizeSplineTriangles(Span<const TerrainSplineCurvePoint> points, const SplineSides& sides,
                              const TerrainVertexRect& rect, Pixel& pixel) noexcept {
    for (usize index = 1; index < points.Size(); ++index) {
        const TerrainSplineCurvePoint& from = points[index - 1];
        const TerrainSplineCurvePoint& to = points[index];
        const TerrainRasterVertex left0 = SplineVertex(from, sides.left, 1.0);
        const TerrainRasterVertex right0 = SplineVertex(from, sides.right, 1.0);
        const TerrainRasterVertex left1 = SplineVertex(to, sides.left, 1.0);
        const TerrainRasterVertex right1 = SplineVertex(to, sides.right, 1.0);
        RasterizeTerrainTriangle(left0, right0, left1, rect, pixel);
        RasterizeTerrainTriangle(right0, left1, right1, rect, pixel);

        const TerrainRasterVertex falloffLeft0 = SplineVertex(from, sides.falloffLeft, 0.0);
        const TerrainRasterVertex falloffLeft1 = SplineVertex(to, sides.falloffLeft, 0.0);
        RasterizeTerrainTriangle(falloffLeft0, left0, falloffLeft1, rect, pixel);
        RasterizeTerrainTriangle(left0, falloffLeft1, left1, rect, pixel);

        const TerrainRasterVertex falloffRight0 = SplineVertex(from, sides.falloffRight, 0.0);
        const TerrainRasterVertex falloffRight1 = SplineVertex(to, sides.falloffRight, 0.0);
        RasterizeTerrainTriangle(right0, falloffRight0, right1, rect, pixel);
        RasterizeTerrainTriangle(falloffRight0, right1, falloffRight1, rect, pixel);
    }
}

usize SplineRowVertices(const TerrainVertexRect& rect) noexcept {
    return static_cast<usize>(rect.max.x - rect.min.x + 1);
}

// 섞기 전의 높이를 줄이는 끝이다. 16 bit 범위보다 훨씬 커서 결과를 바꾸지 않는다.
constexpr double SplineFarHeight = 1.0e12;

// 높이가 쓰는 옆선이다.
constexpr SplineSides SplineHeightSides{
    &TerrainSplineCurvePoint::left, &TerrainSplineCurvePoint::right,
    &TerrainSplineCurvePoint::falloffLeft, &TerrainSplineCurvePoint::falloffRight};

// 칠이 쓰는 옆선이다.
constexpr SplineSides SplineWeightSides{
    &TerrainSplineCurvePoint::layerLeft, &TerrainSplineCurvePoint::layerRight,
    &TerrainSplineCurvePoint::layerFalloffLeft, &TerrainSplineCurvePoint::layerFalloffRight};

// 높이 평면에 섞는다. draw(pixel)이 삼각형들을 그린다.
template <class Draw>
void DrawSplineHeights(bool raises, bool lowers, const TerrainVertexRect& rect,
                       const TerrainSplineHeightPlanes& planes, const Draw& draw) noexcept {
    if (!raises && !lowers) {
        return;
    }

    const usize rowVertices = SplineRowVertices(rect);
    const uint8 flags =
        static_cast<uint8>((lowers ? TerrainAlphaCodec::FlagMin : TerrainAlphaCodec::FlagAdditive) |
                           (raises ? TerrainAlphaCodec::FlagMax : TerrainAlphaCodec::FlagAdditive));
    auto pixel = [&](int32 x, int32 y, const Vec3d& value) noexcept {
        const float alpha =
            math::Clamp(SplineCosineFalloff(value.x) * SplineCosineFalloff(value.y), 0.0f, 1.0f);
        // 셀 수 없이 먼 점은 정수로 바꿀 수 없는 값을 만든다.
        if (!math::IsFinite(alpha) || !math::IsFinite(value.z)) {
            return;
        }

        const usize index =
            static_cast<usize>(y - rect.min.y) * rowVertices + static_cast<usize>(x - rect.min.x);
        const uint16 target = static_cast<uint16>(
            math::Clamp(value.z, 0.0, static_cast<double>(TerrainHeightCodec::MaxValue)));
        const auto store = [](float mixed) noexcept {
            return static_cast<uint16>(math::Clamp(mixed, 0.0f, TerrainHeightCodec::MaxValue));
        };
        uint16& height = planes.heights[index];
        height =
            store(static_cast<float>(target) * alpha + static_cast<float>(height) * (1.0f - alpha));
        uint16& remaining = planes.remaining[index];
        remaining = store(static_cast<float>(remaining) * (1.0f - alpha));
        planes.flags[index] = static_cast<uint8>(planes.flags[index] | flags);
    };
    draw(pixel);

    // UE는 segment마다 평면에 쓰면서 마커 자리(하위 2 bit)를 지운다. 다음 segment가 그 값에서
    // 시작한다.
    for (uint16& remaining : planes.remaining) {
        remaining = static_cast<uint16>(remaining & SplineRemainingMask);
    }
}

// weight 평면에 섞는다. draw(pixel)이 삼각형들을 그린다.
template <class Draw>
void DrawSplineWeights(const TerrainSplineModulation* modulation, IntVec2 terrainMinimum,
                       const TerrainVertexRect& rect, Span<uint8> weights,
                       const Draw& draw) noexcept {
    const usize rowVertices = SplineRowVertices(rect);
    auto pixel = [&](int32 x, int32 y, const Vec3d& value) noexcept {
        float alpha = 0.0f;
        if (modulation == nullptr) {
            alpha = SplineCosineFalloff(value.x) * SplineCosineFalloff(value.y);
        } else {
            const float across = math::Clamp(static_cast<float>(value.x), 0.0f, 1.0f);
            const float along = math::Clamp(static_cast<float>(value.y), 0.0f, 1.0f);
            alpha = modulation->Modulate(across * along,
                                         IntVec2(x - terrainMinimum.x, y - terrainMinimum.y));
        }

        if (!math::IsFinite(alpha)) {
            return;
        }

        uint8& weight = weights[static_cast<usize>(y - rect.min.y) * rowVertices +
                                static_cast<usize>(x - rect.min.x)];
        const float current = static_cast<float>(weight);
        weight = static_cast<uint8>(
            math::Clamp(current + alpha * (SplineFullWeight - current), 0.0f, SplineFullWeight));
    };
    draw(pixel);
}

} // namespace

Vec3d MoveTerrainSplineLocation(const Vec3d& location, const Mat4d& toTerrain) noexcept {
    Vec3d moved = toTerrain.TransformPoint(location);
    moved.z = moved.z * static_cast<double>(TerrainHeightCodec::InverseHeightScale) +
              static_cast<double>(TerrainHeightCodec::MidValue);
    return moved;
}

void MoveTerrainSplinePoints(Span<TerrainSplineCurvePoint> points,
                             const Mat4d& toTerrain) noexcept {
    const auto move = [&toTerrain](Vec3d& position) noexcept {
        position = MoveTerrainSplineLocation(position, toTerrain);
    };
    for (TerrainSplineCurvePoint& point : points) {
        move(point.center);
        move(point.left);
        move(point.right);
        move(point.falloffLeft);
        move(point.falloffRight);
        move(point.layerLeft);
        move(point.layerRight);
        move(point.layerFalloffLeft);
        move(point.layerFalloffRight);
    }
}

void RasterizeTerrainSplineHeights(Span<const TerrainSplineCurvePoint> points, bool raises,
                                   bool lowers, const TerrainVertexRect& rect,
                                   const TerrainSplineHeightPlanes& planes) noexcept {
    DrawSplineHeights(raises, lowers, rect, planes, [&](auto& pixel) noexcept {
        RasterizeSplineTriangles(points, SplineHeightSides, rect, pixel);
    });
}

void RasterizeTerrainSplinePointHeights(const Vec3d& center,
                                        Span<const TerrainSplineCurvePoint> sides, bool raises,
                                        bool lowers, const TerrainVertexRect& rect,
                                        const TerrainSplineHeightPlanes& planes) noexcept {
    if (sides.Size() < TerrainSplineMinPointSides) {
        return;
    }

    DrawSplineHeights(raises, lowers, rect, planes, [&](auto& pixel) noexcept {
        RasterizeSplinePointTriangles(center, sides, SplineHeightSides, rect, pixel);
    });
}

void BlendTerrainSplineHeights(Span<const TerrainSplineCurvePoint> points, bool raises, bool lowers,
                               const TerrainVertexRect& rect, Span<uint16> heights) noexcept {
    if (!raises && !lowers) {
        return;
    }

    const usize rowVertices = SplineRowVertices(rect);
    auto pixel = [&](int32 x, int32 y, const Vec3d& value) noexcept {
        const float alpha =
            math::Clamp(SplineCosineFalloff(value.x) * SplineCosineFalloff(value.y), 0.0f, 1.0f);
        uint16& height = heights[static_cast<usize>(y - rect.min.y) * rowVertices +
                                 static_cast<usize>(x - rect.min.x)];
        // 셀 수 없이 먼 점은 정수로 바꿀 수 없는 값을 만든다.
        if (!math::IsFinite(alpha) || !math::IsFinite(value.z)) {
            return;
        }

        // 16 bit 범위 밖의 곡선은 섞은 뒤에 자른다(UE). 먼 높이는 float에 담기게만 줄인다.
        const float current = static_cast<float>(height);
        const float wanted =
            static_cast<float>(math::Clamp(value.z, -SplineFarHeight, SplineFarHeight));
        const float mixed = current + alpha * (wanted - current);
        const uint16 target =
            static_cast<uint16>(math::Clamp(mixed, 0.0f, TerrainHeightCodec::MaxValue));
        if ((raises && target > height) || (lowers && target < height)) {
            height = target;
        }
    };
    RasterizeSplineTriangles(points, SplineHeightSides, rect, pixel);
}

void RasterizeTerrainSplineWeights(Span<const TerrainSplineCurvePoint> points,
                                   const TerrainSplineModulation* modulation,
                                   IntVec2 terrainMinimum, const TerrainVertexRect& rect,
                                   Span<uint8> weights) noexcept {
    DrawSplineWeights(modulation, terrainMinimum, rect, weights, [&](auto& pixel) noexcept {
        RasterizeSplineTriangles(points, SplineWeightSides, rect, pixel);
    });
}

void RasterizeTerrainSplinePointWeights(const Vec3d& center,
                                        Span<const TerrainSplineCurvePoint> sides,
                                        const TerrainSplineModulation* modulation,
                                        IntVec2 terrainMinimum, const TerrainVertexRect& rect,
                                        Span<uint8> weights) noexcept {
    if (sides.Size() < TerrainSplineMinPointSides) {
        return;
    }

    DrawSplineWeights(modulation, terrainMinimum, rect, weights, [&](auto& pixel) noexcept {
        RasterizeSplinePointTriangles(center, sides, SplineWeightSides, rect, pixel);
    });
}

} // namespace rocks
