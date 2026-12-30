#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintScene.h"

#include "ClothPainter.h"

#include <EditorMesh/ClothPaintSettings.h>
#include <RenderData/RenderSimpleElements.h>

namespace rocks::editor {

namespace {

constexpr uint32 ClothPointWhite = render::RenderSimpleColor(255, 255, 255);
// Gradient의 시작과 끝, Fill이 고를 정점이다.
constexpr uint32 ClothPointGreen = render::RenderSimpleColor(0, 255, 0);
constexpr uint32 ClothPointRed = render::RenderSimpleColor(255, 0, 0);

// 포인터가 맞힌 자리의 그림이다. 브러시를 보이는 도구는 Brush와 Smooth, 브러시로 고르는 Gradient다.
struct ClothPaintHoverDraw {
    const ClothPainter& painter;
    const ClothPaintSettings& settings;
    const ClothPaintPointer& pointer;
    const ClothPaintStrokeView& stroke;
    const render::ViewDesc& view;
    Array<uint32>& found;
    SceneViewElements& out;

    Result<void> Point(uint32 vertex, const Vec3& offset, uint32 color) const noexcept {
        return DrawClothPaintPoint(painter.Mesh().Surface().positions[vertex], offset, color,
                                   settings, view, out);
    }

    Result<void> Collect(const ClothPaintHit& hit) const noexcept {
        return CollectClothPaintVertices(painter.Mesh().Surface(),
                                         painter.BrushAt(settings, hit, pointer, settings.radius),
                                         found);
    }

    // 반지름 radius 안의 가장 가까운 정점 하나다.
    Result<void> Nearest(const ClothPaintHit& hit, float radius, uint32 color) const noexcept {
        const Optional<uint32> vertex = NearestClothPaintVertex(
            painter.Mesh().Surface(), painter.BrushAt(settings, hit, pointer, radius));
        return vertex.HasValue() ? Point(vertex.Value(), Vec3(), color) : Result<void>::Success();
    }

    Result<void> Brush(const ClothPaintHit& hit) const noexcept {
        if (auto drawn = DrawClothPaintBrush(hit, settings, stroke, view, out); !drawn) {
            return drawn;
        }

        if (auto collected = Collect(hit); !collected) {
            return collected;
        }

        const Vec3 offset = ClothPaintBrushOffset(hit);
        for (const uint32 vertex : found) {
            if (auto drawn = Point(vertex, offset, ClothPointWhite); !drawn) {
                return drawn;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Gradient(const ClothPaintHit& hit) const noexcept {
        const uint32 color = pointer.endPoints ? ClothPointRed : ClothPointGreen;
        if (!settings.gradientUsesBrush) {
            return Nearest(hit, ClothPainter::PointQueryRadius, color);
        }

        // 브러시의 흰 점 위에 지금 쪽의 색을 덮는다.
        if (auto drawn = Brush(hit); !drawn) {
            return drawn;
        }

        for (const uint32 vertex : found) {
            if (auto drawn = Point(vertex, Vec3(), color); !drawn) {
                return drawn;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Draw(const ClothPaintHit& hit) const noexcept {
        switch (painter.Tool()) {
        case ClothPaintTool::Brush:
        case ClothPaintTool::Smooth:
            return Brush(hit);
        case ClothPaintTool::Gradient:
            return Gradient(hit);
        case ClothPaintTool::Fill:
            return Nearest(hit, ClothPainter::FillQueryRadius, ClothPointGreen);
        }

        return Result<void>::Success();
    }
};

Result<void> DrawClothGradientPoints(const ClothPainter& painter,
                                     const ClothPaintSettings& settings,
                                     const render::ViewDesc& view,
                                     SceneViewElements& out) noexcept {
    const Span<const ClothGradientPoint> points = painter.GradientPoints();
    const Span<const Vec3> positions = painter.Mesh().Surface().positions;
    for (usize vertex = 0; vertex < points.Size(); ++vertex) {
        if (points[vertex] == ClothGradientPoint::None) {
            continue;
        }

        const uint32 color =
            points[vertex] == ClothGradientPoint::Start ? ClothPointGreen : ClothPointRed;
        if (auto drawn = DrawClothPaintPoint(positions[vertex], Vec3(), color, settings, view, out);
            !drawn) {
            return drawn;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> DrawClothPaintScene(const ClothPainter& painter, const ClothPaintSettings& settings,
                                 const Optional<ClothPaintPointer>& pointer,
                                 const ClothPaintStrokeView& stroke, const render::ViewDesc& view,
                                 Array<uint32>& found, SceneViewElements& out) noexcept {
    if (!painter.IsReady()) {
        return Result<void>::Success();
    }

    const ClothPaintViewRange range =
        ClothPaintViewRangeOf(settings, painter.Tool(), painter.Values());
    if (auto drawn =
            DrawClothPaintMesh(painter.Mesh(), painter.Values(), settings, range, view, out);
        !drawn) {
        return drawn;
    }

    if (painter.Tool() == ClothPaintTool::Gradient) {
        if (auto drawn = DrawClothGradientPoints(painter, settings, view, out); !drawn) {
            return drawn;
        }
    }

    const Optional<ClothPaintHit> hit =
        pointer.HasValue() ? painter.Trace(pointer.Value()) : Optional<ClothPaintHit>();
    if (!hit.HasValue()) {
        return Result<void>::Success();
    }

    return ClothPaintHoverDraw{.painter = painter,
                               .settings = settings,
                               .pointer = pointer.Value(),
                               .stroke = stroke,
                               .view = view,
                               .found = found,
                               .out = out}
        .Draw(hit.Value());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
