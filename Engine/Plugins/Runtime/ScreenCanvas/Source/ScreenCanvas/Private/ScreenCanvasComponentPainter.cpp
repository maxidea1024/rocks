#include "ScreenCanvasComponentPainter.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/Typeface.h>

namespace rocks {

namespace {

constexpr bool SameBlend(ScreenBlend script, ui::PaintBlend paint) noexcept {
    return static_cast<uint8>(script) == static_cast<uint8>(paint);
}

static_assert(SameBlend(ScreenBlend::Translucent, ui::PaintBlend::Translucent) &&
              SameBlend(ScreenBlend::Opaque, ui::PaintBlend::Opaque) &&
              SameBlend(ScreenBlend::Additive, ui::PaintBlend::Additive) &&
              SameBlend(ScreenBlend::Modulate, ui::PaintBlend::Modulate) &&
              SameBlend(ScreenBlend::AlphaComposite, ui::PaintBlend::AlphaComposite) &&
              SameBlend(ScreenBlend::AlphaHoldout, ui::PaintBlend::AlphaHoldout) &&
              ui::PaintBlendCount == 6);

ui::PaintBlend BlendOf(ScreenBlend blend) noexcept {
    return static_cast<ui::PaintBlend>(blend);
}

Box2<float> RectAt(Vec2 position, Vec2 size) noexcept {
    return Box2<float>(position, position + size);
}

ScreenImageOptions ToOptions(const ScreenImageStyle& style) noexcept {
    ScreenImageOptions options;
    options.uvStart = style.uvStart;
    options.uvEnd = style.uvEnd;
    options.color = style.color;
    options.rotation = style.rotation;
    options.pivot = style.pivot;
    options.blend = BlendOf(style.blend);
    return options;
}

} // namespace

bool ScreenCanvasComponentPainter::Finish() noexcept {
    const bool paired = scopes_.IsEmpty() && !popsTooMany_;
    while (!scopes_.IsEmpty()) {
        Pop();
    }

    return paired;
}

bool ScreenCanvasComponentPainter::ToOptions(const ScreenTextStyle& style,
                                             ScreenTextOptions& options) noexcept {
    if (!style.font.IsNull() && !HasAsset(style.font)) {
        return false;
    }

    if (!style.typeface.View().IsEmpty()) {
        const auto typeface = ui::FindOrAddTypeface(style.typeface.View());
        if (!typeface) {
            canvas_.Note(typeface.Error());
            return false;
        }

        options.font.typeface = typeface.Value();
    }

    options.font.font = ui::UiAssetKey{style.font.asset.value};
    options.font.size = style.size;
    options.font.letterSpacing = style.letterSpacing;
    options.font.outline.size = style.outlineSize;
    options.font.outline.color = ui::ColorRef::Specified(style.outlineColor);
    options.scale = style.scale;
    options.color = style.color;
    options.centerX = style.centerX;
    options.centerY = style.centerY;
    options.shadow = style.shadow;
    options.shadowOffset = style.shadowOffset;
    options.shadowColor = style.shadowColor;
    options.wrapWidth = style.wrapWidth;
    return true;
}

template <class T>
bool ScreenCanvasComponentPainter::HasAsset(const SoftObjectRef<T>& asset) noexcept {
    if (asset.objectPath.ByteCount() != 0) {
        canvas_.Note(ErrorCode::InvalidArgument);
        return false;
    }

    return !asset.IsNull();
}

template <class Body>
void ScreenCanvasComponentPainter::WithVertices(Span<const ScreenTrianglePoint> points,
                                                Body&& body) noexcept {
    Array<ScreenVertex> vertices(allocator_);
    if (auto room = vertices.TryReserve(points.Size()); !room) {
        canvas_.Note(room);
        return;
    }

    for (const ScreenTrianglePoint& point : points) {
        ScreenVertex vertex;
        vertex.position = point.position;
        vertex.color = point.color;
        vertex.uv = point.uv;
        (void)vertices.TryPushBack(vertex);
    }

    body(Span<const ScreenVertex>(vertices.Data(), vertices.Size()));
}

void ScreenCanvasComponentPainter::DrawText(StringView text, Vec2 position,
                                            const ScreenTextStyle& style) noexcept {
    ScreenTextOptions options;
    if (ToOptions(style, options)) {
        canvas_.DrawText(text, position, options);
    }
}

Vec2 ScreenCanvasComponentPainter::MeasureText(StringView text,
                                               const ScreenTextStyle& style) noexcept {
    ScreenTextOptions options;
    return ToOptions(style, options) ? canvas_.MeasureText(text, options) : Vec2{};
}

void ScreenCanvasComponentPainter::DrawLine(Vec2 from, Vec2 to, LinearColor color,
                                            float thickness) noexcept {
    canvas_.DrawLine(from, to, color, thickness);
}

void ScreenCanvasComponentPainter::DrawDashedLine(Vec2 from, Vec2 to, LinearColor color,
                                                  float dashLength, float thickness) noexcept {
    canvas_.DrawDashedLine(from, to, color, dashLength, thickness);
}

void ScreenCanvasComponentPainter::DrawPolyline(Span<const Vec2> points, LinearColor color,
                                                float thickness) noexcept {
    canvas_.DrawPolyline(points, color, thickness);
}

void ScreenCanvasComponentPainter::FillRect(Vec2 position, Vec2 size, LinearColor color) noexcept {
    canvas_.FillRect(RectAt(position, size), color);
}

void ScreenCanvasComponentPainter::DrawBox(Vec2 position, Vec2 size, LinearColor color,
                                           float thickness, float dashLength) noexcept {
    canvas_.DrawBox(RectAt(position, size), color, thickness, dashLength);
}

void ScreenCanvasComponentPainter::FillPolygon(Vec2 center, Vec2 radius, int32 sides,
                                               LinearColor color) noexcept {
    canvas_.FillPolygon(center, radius, static_cast<uint32>(math::Max(sides, 0)), color);
}

void ScreenCanvasComponentPainter::FillTriangles(Span<const ScreenTrianglePoint> points,
                                                 ScreenBlend blend) noexcept {
    WithVertices(points, [&](Span<const ScreenVertex> vertices) noexcept {
        canvas_.FillTriangles(vertices, BlendOf(blend));
    });
}

void ScreenCanvasComponentPainter::DrawTexture(const SoftObjectRef<Texture>& texture, Vec2 position,
                                               Vec2 size, const ScreenImageStyle& style) noexcept {
    if (HasAsset(texture)) {
        canvas_.DrawTexture(texture.asset, RectAt(position, size), rocks::ToOptions(style));
    }
}

void ScreenCanvasComponentPainter::DrawMaterial(const SoftObjectRef<MaterialBase>& material,
                                                Vec2 position, Vec2 size,
                                                const ScreenImageStyle& style) noexcept {
    if (HasAsset(material)) {
        canvas_.DrawMaterial(material.asset, RectAt(position, size), rocks::ToOptions(style));
    }
}

void ScreenCanvasComponentPainter::DrawTriangles(const SoftObjectRef<Texture>& texture,
                                                 Span<const ScreenTrianglePoint> points,
                                                 ScreenBlend blend) noexcept {
    if (HasAsset(texture)) {
        WithVertices(points, [&](Span<const ScreenVertex> vertices) noexcept {
            canvas_.DrawTriangles(texture.asset, vertices, BlendOf(blend));
        });
    }
}

void ScreenCanvasComponentPainter::DrawMaterialTriangles(
    const SoftObjectRef<MaterialBase>& material, Span<const ScreenTrianglePoint> points) noexcept {
    if (HasAsset(material)) {
        WithVertices(points, [&](Span<const ScreenVertex> vertices) noexcept {
            canvas_.DrawMaterialTriangles(material.asset, vertices);
        });
    }
}

void ScreenCanvasComponentPainter::DrawRenderTarget(const RenderTargetRef& target, Vec2 position,
                                                    Vec2 size,
                                                    const ScreenImageStyle& style) noexcept {
    const Box2<float> rect = RectAt(position, size);
    const ScreenImageOptions options = rocks::ToOptions(style);
    if (target.IsRuntime()) {
        canvas_.DrawTexture(target.runtime, rect, options);
    } else {
        canvas_.DrawTexture(target.asset, rect, options);
    }
}

void ScreenCanvasComponentPainter::DrawDynamicMaterial(RuntimeMaterialId material, Vec2 position,
                                                       Vec2 size,
                                                       const ScreenImageStyle& style) noexcept {
    canvas_.DrawMaterial(material, RectAt(position, size), rocks::ToOptions(style));
}

void ScreenCanvasComponentPainter::DrawRenderTargetTriangles(const RenderTargetRef& target,
                                                             Span<const ScreenTrianglePoint> points,
                                                             ScreenBlend blend) noexcept {
    WithVertices(points, [&](Span<const ScreenVertex> vertices) noexcept {
        if (target.IsRuntime()) {
            canvas_.DrawTriangles(target.runtime, vertices, BlendOf(blend));
        } else {
            canvas_.DrawTriangles(target.asset, vertices, BlendOf(blend));
        }
    });
}

void ScreenCanvasComponentPainter::DrawDynamicMaterialTriangles(
    RuntimeMaterialId material, Span<const ScreenTrianglePoint> points) noexcept {
    WithVertices(points, [&](Span<const ScreenVertex> vertices) noexcept {
        canvas_.DrawMaterialTriangles(material, vertices);
    });
}

bool ScreenCanvasComponentPainter::Preload(const SoftObjectRef<Texture>& texture) noexcept {
    return HasAsset(texture) && canvas_.Preload(texture.asset);
}

bool ScreenCanvasComponentPainter::PreloadMaterial(
    const SoftObjectRef<MaterialBase>& material) noexcept {
    return HasAsset(material) && canvas_.Preload(material.asset);
}

ScreenPoint ScreenCanvasComponentPainter::Project(const Vec3d& location) noexcept {
    return canvas_.Project(location);
}

Result<ScreenRay> ScreenCanvasComponentPainter::Deproject(Vec2 pixel) noexcept {
    return canvas_.Deproject(pixel);
}

void ScreenCanvasComponentPainter::SelectActors(Vec2 from, Vec2 to, TypeId type, bool fullyEnclosed,
                                                bool collidingOnly,
                                                Array<WeakObjectRef<Actor>>& actors) noexcept {
    actors.Clear();
    ScreenSelectOptions options;
    options.type = type;
    options.fullyEnclosed = fullyEnclosed;
    options.collidingOnly = collidingOnly;
    Array<ObjectHandle> found(allocator_);
    auto selected = canvas_.SelectActorsInRectangle(from, to, found, options);
    if (selected) {
        selected = actors.TryReserve(found.Size());
    }

    if (!selected) {
        canvas_.Note(selected);
        return;
    }

    for (const ObjectHandle actor : found) {
        (void)actors.TryPushBack(WeakObjectRef<Actor>(actor));
    }
}

void ScreenCanvasComponentPainter::AddHitArea(StringView name, Vec2 position, Vec2 size,
                                              const ScreenHitOptions& options) noexcept {
    canvas_.AddHitArea(name, RectAt(position, size), options);
}

void ScreenCanvasComponentPainter::Push(const ScreenCanvasState& previous) noexcept {
    if (auto pushed = scopes_.TryPushBack(previous); !pushed) {
        canvas_.Restore(previous);
        canvas_.Note(pushed);
    }
}

void ScreenCanvasComponentPainter::PushClip(Vec2 position, Vec2 size) noexcept {
    Push(canvas_.BeginClip(RectAt(position, size)));
}

void ScreenCanvasComponentPainter::PushTransform(Vec2 offset, float rotation, Vec2 scale) noexcept {
    ui::AffineTransform2D transform;
    if (offset.IsFinite() && math::IsFinite(rotation) && scale.IsFinite()) {
        const float angle = math::DegreesToRadians(rotation);
        const float sine = math::Sin(angle);
        const float cosine = math::Cos(angle);
        transform = {cosine * scale.x, -sine * scale.y, sine * scale.x,
                     cosine * scale.y, offset.x,        offset.y};
    } else {
        // 짝인 Pop이 바깥 범위를 끝내지 않게 범위는 그대로 둔다.
        canvas_.Note(ErrorCode::InvalidArgument);
    }

    Push(canvas_.BeginTransform(transform));
}

void ScreenCanvasComponentPainter::Pop() noexcept {
    if (scopes_.IsEmpty()) {
        popsTooMany_ = true;
        return;
    }

    canvas_.Restore(scopes_[scopes_.Size() - 1]);
    (void)scopes_.TryRemoveAt(scopes_.Size() - 1);
}

} // namespace rocks
