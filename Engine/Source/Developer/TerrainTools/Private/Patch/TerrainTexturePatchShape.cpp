// 텍스처 패치의 감쇠(Docs/Design/Terrain 15.5절 — UE LandscapeTexturePatchPS.usf).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Patch/TerrainTexturePatchShape.h>

namespace rocks {

namespace {

// 사각형의 변에 놓인 정점도 안쪽이다(UE FLOAT_TOLERANCE).
constexpr double TexturePatchEdgeTolerance = 1.0e-4;

// 안쪽에서 0, 가장자리에서 1이다. margin은 자른 감쇠 거리다.
double RectanglePatchFade(const TerrainTexturePatchShape& shape, const Vec2d& uv,
                          double margin) noexcept {
    const Vec2d distance(
        shape.size.x * math::Min(uv.x - shape.border.x, 1.0 - shape.border.x - uv.x),
        shape.size.y * math::Min(uv.y - shape.border.y, 1.0 - shape.border.y - uv.y));
    if (distance.x < -TexturePatchEdgeTolerance || distance.y < -TexturePatchEdgeTolerance) {
        return 1.0;
    }

    if (margin <= 0.0) {
        return 0.0;
    }

    const Vec2d part = distance / margin;
    if (part.x > 0.0 && part.x < 1.0 && part.y > 0.0 && part.y < 1.0) {
        return math::Min(1.0, (Vec2d(1.0, 1.0) - part).Length());
    }

    return 1.0 - math::Min(1.0, math::Min(part.x, part.y));
}

double CirclePatchFade(const TerrainTexturePatchShape& shape, const Vec2d& uv,
                       double margin) noexcept {
    const double radius = math::Min(shape.size.x, shape.size.y) / 2.0;
    const Vec2d away(shape.size.x * (uv.x - 0.5), shape.size.y * (uv.y - 0.5));
    const double inside = radius - away.Length();
    if (inside <= 0.0) {
        return 1.0;
    }

    return margin > 0.0 ? math::Max(0.0, 1.0 - inside / margin) : 0.0;
}

} // namespace

double TerrainTexturePatchShape::AlphaAt(int32 x, int32 y) const noexcept {
    // 짧은 변의 반을 넘는 감쇠는 가운데를 낮춘다(꼭대기까지 깎인 피라미드).
    const double margin = math::Clamp(falloff, 0.0, math::Min(size.x, size.y) / 2.0);
    const double height = falloff > 0.0 ? margin / falloff : 1.0;
    const Vec2d position = uv.At(x, y);
    const double fade = isRectangle ? RectanglePatchFade(*this, position, margin)
                                    : CirclePatchFade(*this, position, margin);
    if (fade >= 1.0) {
        return 0.0;
    }

    const double wave = math::Cos(math::Min(fade, 1.0) * math::HalfPi<double>);
    return wave * wave * height;
}

} // namespace rocks
