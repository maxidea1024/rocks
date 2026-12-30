#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintDraw.h"

#include "ClothPaintEye.h"
#include "ClothPaintMesh.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorMesh/ClothPaintSettings.h>
#include <RenderData/RenderSimpleElements.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

namespace {

// 와이어프레임 색 = (1 − 면 색 + Bias) × Scale이다(UE ClothMaterial_WF ConstantBiasScale).
constexpr float ClothWireBias = 0.4f;
constexpr float ClothWireScale = 0.2f;

// 브러시 그림의 값이다(UE IMeshPainter::RenderInteractorWidget).
constexpr float ClothBrushBias = 0.15f;
constexpr float ClothBrushNormalLength = 0.35f;
constexpr float ClothBrushEffectSeconds = 0.2f;
constexpr uint32 ClothBrushSides = 128;
constexpr LinearColor ClothBrushIdle(0.3f, 1.0f, 0.3f);
constexpr LinearColor ClothBrushPainting(1.0f, 1.0f, 0.3f);
constexpr LinearColor ClothBrushInnerIdle(0.1f, 0.5f, 0.1f);
constexpr LinearColor ClothBrushInnerPainting(0.5f, 0.5f, 0.1f);

// 면 색의 선형 값이다.
LinearColor ClothValueLinear(float value, const ClothPaintViewRange& range) noexcept {
    if (value == 0.0f) {
        return LinearColor(1.0f, 0.0f, 1.0f);
    }

    if (!(range.max > range.min)) {
        return LinearColor(0.0f, 0.0f, 0.0f);
    }

    const float shade =
        (math::Clamp(value, range.min, range.max) - range.min) / (range.max - range.min);
    return LinearColor(shade, shade, shade);
}

uint32 ClothSimpleColor(const LinearColor& color, uint8 alpha = 255) noexcept {
    const Color encoded = color.ToSRGB();
    return render::RenderSimpleColor(encoded.r, encoded.g, encoded.b, alpha);
}

constexpr uint32 ClothWithAlpha(uint32 color, uint8 alpha) noexcept {
    return (color & 0x00FF'FFFFu) | (static_cast<uint32>(alpha) << 24);
}

// 시점 쪽을 보는 삼각형들이다. UE의 앞면은 Cross(b − a, c − a)의 반대쪽이다(14.3절 2).
class ClothFacing final {
public:
    ClothFacing(const ClothPaintSurface& surface, const ClothPaintEye& eye, bool flip) noexcept
        : surface_(surface), eye_(eye), sign_(flip ? -1.0 : 1.0) {
    }

    // 넓이 0 삼각형은 앞면이 아니다.
    bool IsFront(uint32 triangle) const noexcept {
        const Vec3d a = Corner(triangle, 0);
        const Vec3d normal = Cross(Corner(triangle, 1) - a, Corner(triangle, 2) - a);
        return Dot(eye_.ToEye(a), normal) * sign_ < 0.0;
    }

    Vec3d Corner(uint32 triangle, uint32 corner) const noexcept {
        return Vec3d(surface_.positions[surface_.indices[triangle * 3 + corner]]);
    }

private:
    const ClothPaintSurface& surface_;
    const ClothPaintEye& eye_;
    double sign_;
};

Result<void> AddClothFaces(const ClothPaintSurface& surface, const ClothFacing& facing,
                           Span<const float> values, bool cullBackface,
                           const ClothPaintViewRange& range, uint8 alpha,
                           SceneViewElements& out) noexcept {
    const uint32 triangles = static_cast<uint32>(surface.indices.Size() / 3);
    if (auto reserved = out.ReserveOccluderTriangles(triangles); !reserved) {
        return reserved;
    }

    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        if (cullBackface && !facing.IsFront(triangle)) {
            continue;
        }

        render::RenderSimpleTriangle face;
        face.a = facing.Corner(triangle, 0);
        face.b = facing.Corner(triangle, 1);
        face.c = facing.Corner(triangle, 2);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const float value = values[surface.indices[triangle * 3 + corner]];
            face.colors[corner] = ClothWithAlpha(ClothPaintValueColor(value, range), alpha);
        }

        if (auto added = out.AddOccluderTriangle(face); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 변 하나다. 두 끝의 색이 다르면 가운데에서 나눈다(선 하나는 한 색이다).
Result<void> AddClothWire(const Vec3d& start, const Vec3d& end, uint32 startColor, uint32 endColor,
                          SceneViewElements& out) noexcept {
    if (startColor == endColor) {
        return out.AddLine(render::RenderDepthGroup::Foreground, {start, end, startColor});
    }

    const Vec3d middle = (start + end) * 0.5;
    if (auto first = out.AddLine(render::RenderDepthGroup::Foreground, {start, middle, startColor});
        !first) {
        return first;
    }

    return out.AddLine(render::RenderDepthGroup::Foreground, {middle, end, endColor});
}

Result<void> AddClothWires(const ClothPaintMesh& mesh, const ClothPaintEye& eye,
                           const ClothFacing& facing, Span<const float> values,
                           const ClothPaintViewRange& range, uint8 alpha,
                           SceneViewElements& out) noexcept {
    const Span<const Vec3> positions = mesh.Surface().positions;
    const Span<const ClothPaintFaceEdge> edges = mesh.FaceEdges();
    usize first = 0;
    while (first < edges.Size()) {
        // 같은 변을 쓰는 면들이 이어져 있다. 하나라도 앞면이면 그린다.
        const ClothPaintFaceEdge& edge = edges[first];
        bool front = false;
        usize next = first;
        for (; next < edges.Size() && edges[next].HasSameEnds(edge); ++next) {
            front = front || facing.IsFront(edges[next].triangle);
        }

        first = next;
        if (!front) {
            continue;
        }

        const uint32 startColor =
            ClothWithAlpha(ClothPaintWireColor(values[edge.start], range), alpha);
        const uint32 endColor = ClothWithAlpha(ClothPaintWireColor(values[edge.end], range), alpha);
        if (auto added =
                AddClothWire(eye.Pull(Vec3d(positions[edge.start])),
                             eye.Pull(Vec3d(positions[edge.end])), startColor, endColor, out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 브러시 평면 위의 원이다.
struct ClothBrushPlane {
    Vec3d center{};
    Vec3d axisX{};
    Vec3d axisY{};
};

Result<void> AddClothCircle(const ClothBrushPlane& plane, double radius, uint32 color,
                            const ClothPaintEye& eye, SceneViewElements& out) noexcept {
    if (auto reserved = out.Reserve(render::RenderDepthGroup::Foreground, ClothBrushSides);
        !reserved) {
        return reserved;
    }

    Vec3d previous = eye.InFront(plane.center + plane.axisX * radius);
    for (uint32 side = 1; side <= ClothBrushSides; ++side) {
        double sine;
        double cosine;
        math::SinCos(math::TwoPi<double> * (side % ClothBrushSides) / ClothBrushSides, sine,
                     cosine);
        const Vec3d next =
            eye.InFront(plane.center + (plane.axisX * cosine + plane.axisY * sine) * radius);
        if (auto added = out.AddLine(render::RenderDepthGroup::Foreground, {previous, next, color});
            !added) {
            return added;
        }

        previous = next;
    }

    return Result<void>::Success();
}

} // namespace

uint32 ClothPaintValueColor(float value, const ClothPaintViewRange& range) noexcept {
    return ClothSimpleColor(ClothValueLinear(value, range));
}

uint32 ClothPaintWireColor(float value, const ClothPaintViewRange& range) noexcept {
    const LinearColor face = ClothValueLinear(value, range);
    const auto wire = [](float channel) noexcept {
        return (1.0f - channel + ClothWireBias) * ClothWireScale;
    };
    return ClothSimpleColor(LinearColor(wire(face.r), wire(face.g), wire(face.b)));
}

Result<void> DrawClothPaintMesh(const ClothPaintMesh& mesh, Span<const float> values,
                                const ClothPaintSettings& settings,
                                const ClothPaintViewRange& range, const render::ViewDesc& view,
                                SceneViewElements& out) noexcept {
    const uint8 alpha = LinearColor(0.0f, 0.0f, 0.0f, settings.opacity).QuantizeRound().a;
    if (alpha == 0 || values.Size() != mesh.VertexCount()) {
        return Result<void>::Success();
    }

    const ClothPaintSurface surface = mesh.Surface();
    const ClothPaintEye eye(view);
    const ClothFacing facing(surface, eye, settings.flipNormal);
    if (auto faces =
            AddClothFaces(surface, facing, values, settings.cullBackface, range, alpha, out);
        !faces) {
        return faces;
    }

    return AddClothWires(mesh, eye, facing, values, range, alpha, out);
}

Result<void> DrawClothPaintBrush(const ClothPaintHit& hit, const ClothPaintSettings& settings,
                                 const ClothPaintStrokeView& stroke, const render::ViewDesc& view,
                                 SceneViewElements& out) noexcept {
    const ClothPaintEye eye(view);
    const Vec3d normal(hit.normal);
    ClothBrushPlane plane;
    plane.center = Vec3d(hit.position) + Vec3d(ClothPaintBrushOffset(hit));
    math::FindBestAxisVectors(normal, plane.axisX, plane.axisY);

    const double radius = settings.radius;
    const LinearColor& outer = stroke.painting ? ClothBrushPainting : ClothBrushIdle;
    if (auto circle = AddClothCircle(plane, radius, ClothSimpleColor(outer), eye, out); !circle) {
        return circle;
    }

    const LinearColor& inner = stroke.painting ? ClothBrushInnerPainting : ClothBrushInnerIdle;
    if (auto circle =
            AddClothCircle(plane, radius * settings.falloff, ClothSimpleColor(inner), eye, out);
        !circle) {
        return circle;
    }

    if (stroke.painting && stroke.seconds <= ClothBrushEffectSeconds) {
        const float elapsed = math::Max(stroke.seconds, 0.0f) / ClothBrushEffectSeconds;
        const float progress = stroke.shrinks ? 1.0f - elapsed : elapsed;
        const float grey = 0.1f + progress * 0.4f;
        if (auto circle = AddClothCircle(plane, radius * progress * progress,
                                         ClothSimpleColor(LinearColor(grey, grey, grey)), eye, out);
            !circle) {
            return circle;
        }
    }

    const Vec3d normalEnd = plane.center + normal * (radius * ClothBrushNormalLength);
    return out.AddLine(
        render::RenderDepthGroup::Foreground,
        {eye.InFront(plane.center), eye.InFront(normalEnd), ClothSimpleColor(ClothBrushIdle)});
}

Result<void> DrawClothPaintPoint(const Vec3& position, const Vec3& offset, uint32 color,
                                 const ClothPaintSettings& settings, const render::ViewDesc& view,
                                 SceneViewElements& out) noexcept {
    if (!(settings.vertexPreviewSize > 0.0f)) {
        return Result<void>::Success();
    }

    // 단순 요소의 점은 1픽셀부터다.
    return out.AddPoint(render::RenderDepthGroup::Foreground,
                        {ClothPaintEye(view).InFront(Vec3d(position) + Vec3d(offset)), color,
                         math::Max(settings.vertexPreviewSize, 1.0f)});
}

Vec3 ClothPaintBrushOffset(const ClothPaintHit& hit) noexcept {
    return hit.normal * ClothBrushBias;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
