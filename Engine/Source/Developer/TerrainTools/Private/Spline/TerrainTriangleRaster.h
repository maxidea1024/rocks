#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>

namespace rocks {

// 삼각형의 꼭짓점이다: 지형 정점 좌표의 자리와 삼각형 안에서 보간할 세 값이다.
struct TerrainRasterVertex {
    Vec2 position;
    Vec3d value;
};

namespace terrain_raster {

// 0에 가까운 높이 차는 이 값으로 바꿔 나눈다(UE_SMALL_NUMBER).
inline constexpr float SmallNumber = 1.0e-8f;

template <class T>
void Exchange(T& left, T& right) noexcept {
    const T kept = left;
    left = right;
    right = kept;
}

inline float RowDifference(float from, float to) noexcept {
    const float difference = to - from;
    if (math::Abs(difference) <= SmallNumber) {
        return difference >= 0.0f ? SmallNumber : -SmallNumber;
    }

    return difference;
}

// ceil(value)를 [low, high]로 자른다. NaN은 low다.
inline int32 ClampedCeil(float value, int32 low, int32 high) noexcept {
    if (!(value > static_cast<float>(low))) {
        return low;
    }

    return value >= static_cast<float>(high) ? high : math::CeilToInt32(value);
}

// 한 변이다: 첫 줄의 x와 값, 한 줄 내려갈 때의 변화다.
struct Edge {
    float x = 0.0f;
    float xStep = 0.0f;
    Vec3d value;
    Vec3d valueStep;
};

template <class Pixel>
void FillTrapezoid(const Edge& first, const Edge& second, float top, float bottom,
                   const TerrainVertexRect& clip, Pixel& pixel) noexcept {
    const int32 lastY = ClampedCeil(bottom, clip.min.y, clip.max.y + 1);
    for (int32 y = ClampedCeil(top, clip.min.y, clip.max.y + 1); y < lastY; ++y) {
        const float down = static_cast<float>(y) - top;
        float left = first.x + first.xStep * down;
        float right = second.x + second.xStep * down;
        Vec3d leftValue = first.value + first.valueStep * static_cast<double>(down);
        Vec3d rightValue = second.value + second.valueStep * static_cast<double>(down);
        if (left > right) {
            terrain_raster::Exchange(left, right);
            terrain_raster::Exchange(leftValue, rightValue);
        }

        if (!(right > left)) {
            continue;
        }

        const Vec3d step = (rightValue - leftValue) * (1.0 / static_cast<double>(right - left));
        const int32 lastX = ClampedCeil(right, clip.min.x, clip.max.x + 1);
        for (int32 x = ClampedCeil(left, clip.min.x, clip.max.x + 1); x < lastX; ++x) {
            pixel(x, y, leftValue + step * static_cast<double>(static_cast<float>(x) - left));
        }
    }
}

} // namespace terrain_raster

// 삼각형 안의 정점마다 pixel(x, y, 보간한 값)을 부른다(Docs/Design/Terrain 8.12.3절 — UE
// FTriangleRasterizer, Raster.h). 정점은 y가 [ceil(위), ceil(아래)), 그 줄에서 x가 [ceil(왼쪽),
// ceil(오른쪽))이다. 그래서 변을 나눈 두 삼각형이 같은 정점을 두 번 칠하지 않는다. clip 밖은 부르지
// 않고, 정점의 값은 clip과 상관없이 같다(이웃한 component의 경계 정점이 같은 값을 얻는다).
//
// 사용 예:
//   auto pixel = [&](int32 x, int32 y, const Vec3d& value) noexcept { ... };
//   RasterizeTerrainTriangle(a, b, c, rect, pixel);
template <class Pixel>
void RasterizeTerrainTriangle(TerrainRasterVertex top, TerrainRasterVertex middle,
                              TerrainRasterVertex bottom, const TerrainVertexRect& clip,
                              Pixel& pixel) noexcept {
    if (middle.position.y < top.position.y && middle.position.y <= bottom.position.y) {
        terrain_raster::Exchange(top, middle);
    } else if (bottom.position.y < top.position.y && bottom.position.y <= middle.position.y) {
        terrain_raster::Exchange(top, bottom);
    }

    if (middle.position.y > bottom.position.y) {
        terrain_raster::Exchange(middle, bottom);
    }

    const float topToMiddle = terrain_raster::RowDifference(top.position.y, middle.position.y);
    const float topToBottom = terrain_raster::RowDifference(top.position.y, bottom.position.y);
    const float middleToBottom =
        terrain_raster::RowDifference(middle.position.y, bottom.position.y);
    const auto edge = [](const TerrainRasterVertex& from, const TerrainRasterVertex& to,
                         float rows) noexcept {
        terrain_raster::Edge made;
        made.x = from.position.x;
        made.xStep = (to.position.x - from.position.x) / rows;
        made.value = from.value;
        made.valueStep = (to.value - from.value) * (1.0 / static_cast<double>(rows));
        return made;
    };

    // 긴 변은 위에서 아래까지 하나고, 가운데 꼭짓점의 줄에서 둘로 나눈다.
    terrain_raster::Edge longEdge = edge(top, bottom, topToBottom);
    terrain_raster::FillTrapezoid(edge(top, middle, topToMiddle), longEdge, top.position.y,
                                  middle.position.y, clip, pixel);
    longEdge.x += longEdge.xStep * topToMiddle;
    longEdge.value = longEdge.value + longEdge.valueStep * static_cast<double>(topToMiddle);
    terrain_raster::FillTrapezoid(edge(middle, bottom, middleToBottom), longEdge, middle.position.y,
                                  bottom.position.y, clip, pixel);
}

} // namespace rocks
