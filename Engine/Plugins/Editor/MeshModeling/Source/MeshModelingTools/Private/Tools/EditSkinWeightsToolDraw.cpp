#include "EditSkinWeightsTool.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <RenderData/RenderSimpleElements.h>

// 붓의 그림이다(Docs/Design/MeshModeling 6.5절 — UE UBrushStampIndicator::Render).
namespace rocks::editor {

namespace edit_skin_weights_draw_file {

constexpr uint32 CircleSteps = 32;
constexpr uint32 OuterColor = render::RenderSimpleColor(0, 255, 0);
constexpr uint32 AdjustColor = render::RenderSimpleColor(255, 255, 255);
constexpr uint32 InnerColor = render::RenderSimpleColor(255, 255, 0);
constexpr float OuterThickness = 2.0f;
constexpr float InnerThickness = 1.0f;
constexpr float OverlapTolerance = 1.0e-4f;

struct CirclePlane {
    Vec3d center{};
    Vec3d axisX{};
    Vec3d axisY{};
};

Result<void> AddCircle(const CirclePlane& plane, double radius, uint32 color, float thickness,
                       SceneViewElements& out) noexcept {
    Vec3d last = plane.center + plane.axisX * radius;
    for (uint32 step = 1; step <= CircleSteps; ++step) {
        const double angle =
            2.0 * math::Pi<double> * static_cast<double>(step) / static_cast<double>(CircleSteps);
        const Vec3d next = plane.center + plane.axisX * (radius * math::Cos(angle)) +
                           plane.axisY * (radius * math::Sin(angle));
        if (auto added =
                out.AddLine(render::RenderDepthGroup::Foreground, {last, next, color, thickness});
            !added) {
            return added;
        }

        last = next;
    }

    return Result<void>::Success();
}

} // namespace edit_skin_weights_draw_file

using namespace edit_skin_weights_draw_file;

Result<void> EditSkinWeightsTool::DrawElements(const render::ViewDesc& view,
                                               SceneViewElements& out) noexcept {
    (void)view;
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (!brush_ || settings == nullptr) {
        return Result<void>::Success();
    }

    const Vec3d center = brush_->position;
    const double radius = settings->RadiusOf(settings->shownMode);
    const EditSkinWeightsBrush& brush = settings->BrushOf(settings->shownMode);
    const uint32 outer = press_ == Press::Adjust ? AdjustColor : OuterColor;
    if (settings->falloffMode == EditSkinWeightsFalloff::Volume) {
        const CirclePlane planes[] = {{center, Vec3d(1, 0, 0), Vec3d(0, 1, 0)},
                                      {center, Vec3d(0, 1, 0), Vec3d(0, 0, 1)},
                                      {center, Vec3d(0, 0, 1), Vec3d(1, 0, 0)}};
        for (const CirclePlane& plane : planes) {
            if (auto added = AddCircle(plane, radius, outer, OuterThickness, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    CirclePlane plane{.center = center};
    math::FindBestAxisVectors(brush_->normal, plane.axisX, plane.axisY);
    // 바깥 원과 겹치면 그리지 않는다.
    if (!math::IsNearlyEqual(brush.falloff, 1.0f, OverlapTolerance)) {
        if (auto added = AddCircle(plane, radius * brush.falloff, InnerColor, InnerThickness, out);
            !added) {
            return added;
        }
    }

    const Vec3d end = center + brush_->normal * (radius * brush.strength);
    if (auto added = out.AddLine(render::RenderDepthGroup::Foreground,
                                 {center, end, InnerColor, InnerThickness});
        !added) {
        return added;
    }

    return AddCircle(plane, radius, outer, OuterThickness, out);
}

} // namespace rocks::editor
