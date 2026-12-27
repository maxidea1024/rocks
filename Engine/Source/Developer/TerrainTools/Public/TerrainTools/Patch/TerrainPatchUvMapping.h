#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 지형 정점 (x, y)를 텍스처 uv로 옮기는 2D affine 식이다(Docs/Design/Terrain 15.5절 — UE
// LandscapeTexturePatchPS.usf의 InHeightmapToPatchUV).
//
// 사용 예:
//   const TerrainPatchUvMapping uv{Vec2d(0.0, 0.0), Vec2d(0.1, 0.0), Vec2d(0.0, 0.1)};
//   const Vec2d middle = uv.At(5, 5);   // (0.5, 0.5)
struct TerrainPatchUvMapping {
    // 정점 (0, 0)의 uv와, x나 y가 1 늘 때의 변화다.
    Vec2d origin;
    Vec2d stepX;
    Vec2d stepY;

    Vec2d At(int32 x, int32 y) const noexcept {
        return origin + stepX * static_cast<double>(x) + stepY * static_cast<double>(y);
    }

    // 되돌릴 수 있는지다. 아니면 모든 정점이 한 줄에 모인다.
    bool IsInvertible() const noexcept {
        const double determinant = Determinant();
        return math::IsFinite(determinant) && determinant != 0.0;
    }

    // uv가 놓인 정점 자리다. IsInvertible이어야 한다.
    Vec2d VertexAt(const Vec2d& uv) const noexcept {
        const Vec2d away = uv - origin;
        const double determinant = Determinant();
        return Vec2d((away.x * stepY.y - away.y * stepY.x) / determinant,
                     (stepX.x * away.y - stepX.y * away.x) / determinant);
    }

private:
    double Determinant() const noexcept {
        return stepX.x * stepY.y - stepX.y * stepY.x;
    }
};

} // namespace rocks
