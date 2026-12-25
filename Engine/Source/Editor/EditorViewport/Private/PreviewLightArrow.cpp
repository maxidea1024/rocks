#include "PreviewLightArrow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <RenderData/RenderSimpleElements.h>

// 미리보기 방향광 화살표다(Docs/Design/RocksStrata 48.4절 4).
namespace rocks::editor {

namespace {

// UE UViewportLightRotationInteraction::Render의 값(cm, 비율)이다.
constexpr double MinimumCursorRadius = 100.0;
constexpr double MinimumArrowLength = 10.0;
constexpr double ArrowLengthPerRadius = 0.2;
constexpr double ArrowHeadPerLength = 0.1;
// 선 두께(화면 픽셀)다. UE는 화살표 길이에 비례하고 2가 가장 작다.
constexpr float ArrowLinePixels = 2.0f;

} // namespace

Result<void> AppendPreviewLightArrow(const EditorViewportProjection& projection, const Vec2d& pixel,
                                     const Quatd& rotation, const Color& color,
                                     SceneViewElements& out) noexcept {
    // 커서 광선에서 원점에 가장 가까운 점까지의 거리다.
    const Ray<double> ray = projection.PixelToRay(pixel);
    const double along = math::Max(-Dot(ray.origin, ray.direction), 0.0);
    const double radius =
        math::Max((ray.origin + ray.direction * along).Length(), MinimumCursorRadius);
    const double length = math::Max(radius * ArrowLengthPerRadius, MinimumArrowLength);
    const double head = length * ArrowHeadPerLength;
    const Vec3d forward = rotation.GetAxisX();
    const Vec3d side = rotation.GetAxisY() * head;
    const Vec3d up = rotation.GetAxisZ() * head;
    const Vec3d start = forward * -(radius + length * 0.5);
    const Vec3d tip = start + forward * length;
    const Vec3d neck = tip - forward * head;
    const Vec3d ends[] = {start, neck + side + up, neck + side - up, neck - side + up,
                          neck - side - up};
    const uint32 packed = render::RenderSimpleColor(color.r, color.g, color.b);
    for (const Vec3d& end : ends) {
        if (auto added = out.AddLine(
                render::RenderDepthGroup::World,
                {.start = tip, .end = end, .color = packed, .thickness = ArrowLinePixels});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
