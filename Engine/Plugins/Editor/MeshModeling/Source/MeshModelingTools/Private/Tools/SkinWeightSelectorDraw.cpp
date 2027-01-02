#include "SkinWeightSelector.h"
#include "SkinWeightView.h"

#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>
#include <RenderData/RenderSimpleElements.h>

// 고른 요소의 그림이다(Docs/Design/MeshModeling 7.8절 — UE UPolygonSelectionMechanic::Render와
// UMeshElementsVisualizer).
namespace rocks::editor {

namespace skin_weight_selector_draw_file {

using render::RenderDepthGroup;
using render::RenderSimpleColor;

constexpr LinearColor VertexColor{0.78f, 0.0f, 0.78f};
constexpr LinearColor FaceColor{0.886f, 0.672f, 0.473f};
constexpr uint32 EdgeColor = RenderSimpleColor(255, 0, 0);
constexpr uint32 SelectedVertexColor = RenderSimpleColor(255, 255, 0);
constexpr uint32 SelectedEdgeColor = RenderSimpleColor(255, 215, 0);
constexpr uint32 HoverColor = RenderSimpleColor(0, 255, 0);
constexpr uint32 HoverEndColor = RenderSimpleColor(0, 0, 255);
constexpr uint32 MarqueeColor = RenderSimpleColor(255, 255, 255);

constexpr float PointSize = 5.0f;
constexpr float HoverEndSize = 10.0f;
constexpr float EdgeThickness = 1.0f;
constexpr float HoverThickness = 4.0f;
// 면 위의 선이 깜빡이지 않게 깊이를 당긴다.
constexpr float EdgeDepthBias = 0.0001f;
// 점과 면을 눈 쪽으로 옮기는 거리다. 원근은 눈까지 거리에 대한 비, 직교는 픽셀 수다.
constexpr double NudgeRatio = 0.001;
constexpr double NudgePixels = 1.0;

constexpr double HoverCircleDegrees = 0.5;
constexpr double HoverCircleOrthoShare = 1.0 / 180.0;
constexpr uint32 HoverCircleSteps = 16;

// 옆으로 선 면의 밝기다. 눈을 마주 본 면은 1이다.
constexpr float LeastShade = 0.35f;

// 논리 픽셀이다. 창의 네모 고르기와 같다.
constexpr double DashLength = 12.0;
constexpr double DashPeriod = 18.0;
// 네모를 그리는 평면의 눈에서의 거리(cm)다.
constexpr double MarqueeDistance = 20.0;

uint32 ToSimpleColor(const LinearColor& color) noexcept {
    const Color encoded = color.ToSRGB();
    return RenderSimpleColor(encoded.r, encoded.g, encoded.b);
}

Vec3d TowardEye(const SkinWeightView& view, const Vec3d& point) noexcept {
    const EditorViewportProjection& projection = view.projection;
    return projection.IsPerspective() ? point + (projection.ViewLocation() - point) * NudgeRatio
                                      : point - projection.Axes().forward *
                                                    (projection.WorldPerPixel(point) * NudgePixels);
}

Result<void> AddHoverCircle(const SkinWeightView& view, const Vec3d& center,
                            SceneViewElements& out) noexcept {
    const EditorViewportProjection& projection = view.projection;
    const double radius = projection.IsPerspective()
                              ? (center - projection.ViewLocation()).Length() *
                                    math::Tan(math::DegreesToRadians(HoverCircleDegrees))
                              : projection.WorldPerPixel(center) *
                                    static_cast<double>(projection.PixelSize().x) *
                                    HoverCircleOrthoShare;
    const Vec3d right = projection.Axes().right * radius;
    const Vec3d up = projection.Axes().up * radius;
    Vec3d last = center + right;
    for (uint32 step = 1; step <= HoverCircleSteps; ++step) {
        const double angle = 2.0 * math::Pi<double> * step / HoverCircleSteps;
        const Vec3d next = center + right * math::Cos(angle) + up * math::Sin(angle);
        if (auto added =
                out.AddLine(RenderDepthGroup::Foreground, {last, next, HoverColor, HoverThickness});
            !added) {
            return added;
        }

        last = next;
    }

    return Result<void>::Success();
}

} // namespace skin_weight_selector_draw_file

using namespace skin_weight_selector_draw_file;

Result<void> SkinWeightSelector::DrawElements(const SkinWeightView& view, MeshElementKind element,
                                              SceneViewElements& out) const noexcept {
    const Span<const Vec3d> positions = view.surface.Positions();
    auto done = Result<void>::Success();
    if (element == MeshElementKind::Vertex) {
        const uint32 color = ToSimpleColor(VertexColor);
        done = out.ReservePoints(RenderDepthGroup::World, mesh_->VertexCount());
        for (const uint32 vertex : mesh_->Vertices()) {
            if (done) {
                done = out.AddPoint(RenderDepthGroup::World,
                                    {TowardEye(view, positions[vertex]), color, PointSize});
            }
        }
    } else if (element == MeshElementKind::Edge) {
        done = out.Reserve(RenderDepthGroup::World, mesh_->EdgeCount());
        for (const uint32 edge : mesh_->Edges()) {
            if (done) {
                const MeshIndexPair ends = mesh_->EdgeVertices(edge);
                done = out.AddLine(RenderDepthGroup::World, {.start = positions[ends[0]],
                                                             .end = positions[ends[1]],
                                                             .color = EdgeColor,
                                                             .thickness = EdgeThickness,
                                                             .depthBias = EdgeDepthBias});
            }
        }
    }

    if (done) {
        done = DrawSelection(view, out);
    }

    if (done) {
        done = DrawHover(view, out);
    }

    if (!done) {
        return done;
    }

    return DrawMarquee(view, out);
}

Result<void> SkinWeightSelector::DrawSelection(const SkinWeightView& view,
                                               SceneViewElements& out) const noexcept {
    const Span<const Vec3d> positions = view.surface.Positions();
    const MeshElementKind kind = selection_.Kind();
    if (kind == MeshElementKind::Triangle) {
        for (const uint32 triangle : selection_.Ids()) {
            const MeshIndexTriple corners = mesh_->TriangleVertices(triangle);
            const Vec3d& a = positions[corners[0]];
            const Vec3d& b = positions[corners[1]];
            const Vec3d& c = positions[corners[2]];
            const Vec3d normal = Cross(c - a, b - a);
            const double length = normal.Length();
            const double facing =
                length > 0.0 ? -Dot(normal, view.projection.ViewDirectionTo(a)) / length : 0.0;
            if (facing <= 0.0) {
                continue;
            }

            const float shade = LeastShade + (1.0f - LeastShade) * static_cast<float>(facing);
            if (auto added =
                    out.AddTriangle(RenderDepthGroup::World,
                                    render::RenderSimpleTriangle::Solid(
                                        TowardEye(view, a), TowardEye(view, b), TowardEye(view, c),
                                        ToSimpleColor(FaceColor * shade)));
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    if (kind == MeshElementKind::Edge) {
        for (const uint32 edge : selection_.Ids()) {
            const MeshIndexPair ends = mesh_->EdgeVertices(edge);
            if (auto added = out.AddLine(
                    RenderDepthGroup::Foreground,
                    {positions[ends[0]], positions[ends[1]], SelectedEdgeColor, EdgeThickness});
                !added) {
                return added;
            }
        }

        // 원근에서는 모서리만 보인다. 직교에서는 시선과 나란한 모서리가 점이 되므로 끝도 보인다.
        if (view.projection.IsPerspective()) {
            return Result<void>::Success();
        }
    }

    for (const uint32 vertex : vertices_) {
        if (auto added = out.AddPoint(RenderDepthGroup::Foreground,
                                      {positions[vertex], SelectedVertexColor, PointSize});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkinWeightSelector::DrawHover(const SkinWeightView& view,
                                           SceneViewElements& out) const noexcept {
    const Span<const Vec3d> positions = view.surface.Positions();
    for (const uint32 id : hovered_) {
        auto added = Result<void>::Success();
        if (hoveredKind_ == MeshElementKind::Vertex) {
            added = AddHoverCircle(view, positions[id], out);
        } else if (hoveredKind_ == MeshElementKind::Edge) {
            const MeshIndexPair ends = mesh_->EdgeVertices(id);
            added =
                out.AddLine(RenderDepthGroup::Foreground,
                            {positions[ends[0]], positions[ends[1]], HoverColor, HoverThickness});
            for (int end = 0; added && !view.projection.IsPerspective() && end < 2; ++end) {
                added = out.AddPoint(RenderDepthGroup::Foreground,
                                     {positions[ends[end]], HoverEndColor, HoverEndSize});
            }
        } else {
            const MeshIndexTriple corners = mesh_->TriangleVertices(id);
            added = out.AddTriangle(RenderDepthGroup::World,
                                    render::RenderSimpleTriangle::Solid(
                                        TowardEye(view, positions[corners[0]]),
                                        TowardEye(view, positions[corners[1]]),
                                        TowardEye(view, positions[corners[2]]), HoverColor));
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SkinWeightSelector::DrawMarquee(const SkinWeightView& view,
                                             SceneViewElements& out) const noexcept {
    if (!marquee_ || marquee_->from == marquee_->to) {
        return Result<void>::Success();
    }

    const Vec2d low(math::Min(marquee_->from.x, marquee_->to.x),
                    math::Min(marquee_->from.y, marquee_->to.y));
    const Vec2d high(math::Max(marquee_->from.x, marquee_->to.x),
                     math::Max(marquee_->from.y, marquee_->to.y));
    const auto placeAt = [&](const Vec2d& pixel) noexcept {
        const Ray<double> ray = view.projection.PixelToRay(pixel);
        return ray.origin + ray.direction * MarqueeDistance;
    };
    // 네 변을 왼쪽에서 오른쪽, 위에서 아래로 긋는다.
    const Vec2d sides[][2] = {{low, Vec2d(high.x, low.y)},
                              {Vec2d(low.x, high.y), high},
                              {low, Vec2d(low.x, high.y)},
                              {Vec2d(high.x, low.y), high}};
    for (const auto& side : sides) {
        const Vec2d along = side[1] - side[0];
        const double length = along.x + along.y;
        for (double at = 0.0; at < length; at += DashPeriod * view.dpiScale) {
            const double end = math::Min(at + DashLength * view.dpiScale, length);
            if (auto added = out.AddLine(RenderDepthGroup::Foreground,
                                         {placeAt(side[0] + along * (at / length)),
                                          placeAt(side[0] + along * (end / length)), MarqueeColor,
                                          EdgeThickness});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> SkinWeightSelector::DrawGroupEdges(const SkinWeightView& view,
                                                const EditSkinWeightsToolSettings& settings,
                                                SceneViewElements& out) const noexcept {
    if (!settings.showPolygroupEdges || groupEdges_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const Vec3d> positions = view.surface.Positions();
    const Color& color = settings.polygroupEdgeColor;
    const uint32 shown = RenderSimpleColor(color.r, color.g, color.b);
    if (auto reserved = out.Reserve(RenderDepthGroup::World, groupEdges_.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 edge : groupEdges_) {
        const MeshIndexPair ends = mesh_->EdgeVertices(edge);
        if (auto added =
                out.AddLine(RenderDepthGroup::World, {.start = positions[ends[0]],
                                                      .end = positions[ends[1]],
                                                      .color = shown,
                                                      .thickness = settings.polygroupEdgeThickness,
                                                      .depthBias = EdgeDepthBias});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
