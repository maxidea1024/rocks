#include "FoliageBrushDrawing.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks {

namespace {

constexpr uint32 BrushSides = 48;
constexpr uint32 BrushRings = 8;
constexpr float BrushLineThickness = 2.0f;
// 원을 면에서 띄우는 거리다(반지름의 비율). 면과 같은 깊이라 깜빡이지 않게 한다.
constexpr double BrushLift = 0.01;
constexpr Color BrushColor(255, 255, 255);
constexpr Color SingleBrushColor(90, 230, 120);

// 면의 두 축과 법선으로 붓의 점을 만든다.
class BrushDome final {
public:
    explicit BrushDome(const FoliageBrushShape& brush) noexcept
        : center_(brush.center + brush.normal * (brush.radius * BrushLift)), normal_(brush.normal),
          radius_(brush.radius) {
        // 법선과 가장 덜 나란한 축에서 시작한다.
        const Vec3d away = math::Abs(normal_.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        right_ = Cross(away, normal_).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        forward_ = Cross(normal_, right_);
    }

    // ring 0이 면에 닿은 원이고 BrushRings가 꼭대기다.
    Vec3d At(uint32 ring, uint32 side) const noexcept {
        const double height = math::HalfPi<double> * ring / BrushRings;
        const double turn = math::TwoPi<double> * (side % BrushSides) / BrushSides;
        const Vec3d around = right_ * math::Cos(turn) + forward_ * math::Sin(turn);
        return center_ + (around * math::Cos(height) + normal_ * math::Sin(height)) * radius_;
    }

private:
    Vec3d center_;
    Vec3d normal_;
    Vec3d right_{};
    Vec3d forward_{};
    double radius_;
};

Result<void> AppendCircle(const BrushDome& dome, const Color& color,
                          editor::SceneViewElements& elements) noexcept {
    if (auto reserved = elements.Reserve(render::RenderDepthGroup::World, BrushSides); !reserved) {
        return reserved;
    }

    const uint32 packed = render::RenderSimpleColor(color.r, color.g, color.b);
    for (uint32 side = 0; side < BrushSides; ++side) {
        const render::RenderSimpleLine line{.start = dome.At(0, side),
                                            .end = dome.At(0, side + 1),
                                            .color = packed,
                                            .thickness = BrushLineThickness};
        if (auto added = elements.AddLine(render::RenderDepthGroup::World, line); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AppendDome(const BrushDome& dome, const Color& color, uint8 alpha,
                        editor::SceneViewElements& elements) noexcept {
    // 꼭대기의 띠만 삼각형이 하나다.
    constexpr usize Count = static_cast<usize>(BrushSides) * (BrushRings * 2 - 1);
    if (auto reserved = elements.ReserveTriangles(render::RenderDepthGroup::World, Count);
        !reserved) {
        return reserved;
    }

    const uint32 packed = render::RenderSimpleColor(color.r, color.g, color.b, alpha);
    for (uint32 ring = 0; ring < BrushRings; ++ring) {
        for (uint32 side = 0; side < BrushSides; ++side) {
            const Vec3d low = dome.At(ring, side);
            const Vec3d nextLow = dome.At(ring, side + 1);
            const Vec3d high = dome.At(ring + 1, side);
            if (auto added = elements.AddTriangle(
                    render::RenderDepthGroup::World,
                    render::RenderSimpleTriangle::Solid(low, nextLow, high, packed));
                !added) {
                return added;
            }

            if (ring + 1 == BrushRings) {
                continue;
            }

            if (auto added =
                    elements.AddTriangle(render::RenderDepthGroup::World,
                                         render::RenderSimpleTriangle::Solid(
                                             nextLow, dome.At(ring + 1, side + 1), high, packed));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> AppendFoliageBrush(const FoliageBrushShape& brush,
                                editor::SceneViewElements& elements) noexcept {
    if (!(brush.radius > 0.0)) {
        return Result<void>::Success();
    }

    const BrushDome dome(brush);
    const Color& color = brush.isSingle ? SingleBrushColor : BrushColor;
    if (auto drawn = AppendCircle(dome, color, elements); !drawn) {
        return drawn;
    }

    const float opacity = math::Clamp(brush.opacity, 0.0f, 1.0f);
    const auto alpha = static_cast<uint8>(math::Round(opacity * 255.0f));
    return alpha == 0 ? Result<void>::Success() : AppendDome(dome, color, alpha, elements);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
