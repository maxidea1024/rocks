#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 한 축의 이웃 texel 둘과 뒤엣것의 몫이다.
struct TerrainPatchTexelAxis {
    // 0–1 밖은 되풀이한다. coordinate는 유한하고 size는 1 이상이다.
    static TerrainPatchTexelAxis At(double coordinate, int32 size) noexcept {
        const double wrapped = coordinate - math::Floor(coordinate);
        const double texel = wrapped * static_cast<double>(size) - 0.5;
        const double base = math::Floor(texel);
        // wrapped가 0–1이므로 base는 −1부터 size − 1까지다.
        const int32 index = static_cast<int32>(base);
        TerrainPatchTexelAxis axis;
        axis.first = index < 0 ? size - 1 : math::Min(index, size - 1);
        axis.second = index + 1 >= size ? 0 : index + 1;
        axis.fraction = texel - base;
        return axis;
    }

    int32 first = 0;
    int32 second = 0;
    double fraction = 0.0;
};

// 크기 size인 texel들을 uv 자리에서 bilinear와 wrap으로 읽는다(Docs/Design/Terrain 15.5절 — UE
// LandscapeTexturePatchPS.usf의 샘플러). read(usize)는 위 줄부터 센 texel의 값(double)이다.
// 비었거나 uv가 유한하지 않으면 0이다.
template <class Read>
double SampleTerrainPatchTexels(IntVec2 size, const Vec2d& uv, const Read& read) noexcept {
    if (size.x <= 0 || size.y <= 0 || !uv.IsFinite()) {
        return 0.0;
    }

    const TerrainPatchTexelAxis x = TerrainPatchTexelAxis::At(uv.x, size.x);
    const TerrainPatchTexelAxis y = TerrainPatchTexelAxis::At(uv.y, size.y);
    const usize top = static_cast<usize>(y.first) * static_cast<usize>(size.x);
    const usize bottom = static_cast<usize>(y.second) * static_cast<usize>(size.x);
    const usize left = static_cast<usize>(x.first);
    const usize right = static_cast<usize>(x.second);
    return math::Lerp(math::Lerp(read(top + left), read(top + right), x.fraction),
                      math::Lerp(read(bottom + left), read(bottom + right), x.fraction),
                      y.fraction);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
