// 텍스처 패치가 읽는 값(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatchPS.usf의 샘플러).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <Terrain/Patches/TerrainPatchImage.h>

namespace rocks {

namespace {

// 한 축의 이웃 texel 둘과 뒤엣것의 몫이다.
struct PatchImageAxis {
    int32 first = 0;
    int32 second = 0;
    double fraction = 0.0;
};

PatchImageAxis PatchImageAxisAt(double coordinate, int32 size) noexcept {
    const double wrapped = coordinate - math::Floor(coordinate);
    const double texel = wrapped * static_cast<double>(size) - 0.5;
    const double base = math::Floor(texel);
    // wrapped가 0–1이므로 base는 −1부터 size − 1까지다.
    const int32 index = static_cast<int32>(base);
    PatchImageAxis axis;
    axis.first = index < 0 ? size - 1 : math::Min(index, size - 1);
    axis.second = index + 1 >= size ? 0 : index + 1;
    axis.fraction = texel - base;
    return axis;
}

} // namespace

double TerrainPatchImage::Sample(const Vec2d& uv) const noexcept {
    if (size.x <= 0 || size.y <= 0 || !uv.IsFinite()) {
        return 0.0;
    }

    const PatchImageAxis x = PatchImageAxisAt(uv.x, size.x);
    const PatchImageAxis y = PatchImageAxisAt(uv.y, size.y);
    const auto texel = [this](int32 column, int32 row) noexcept {
        const usize index =
            static_cast<usize>(row) * static_cast<usize>(size.x) + static_cast<usize>(column);
        return static_cast<double>(values[index]);
    };
    const double top = math::Lerp(texel(x.first, y.first), texel(x.second, y.first), x.fraction);
    const double bottom =
        math::Lerp(texel(x.first, y.second), texel(x.second, y.second), x.fraction);
    return math::Lerp(top, bottom, y.fraction);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
