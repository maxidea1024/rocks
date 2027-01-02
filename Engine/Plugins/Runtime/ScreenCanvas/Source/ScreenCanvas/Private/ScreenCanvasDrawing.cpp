#include "ScreenCanvasDrawing.h"

#include <ScreenCanvas/ScreenCanvas.h>

#include "ScreenCanvasTarget.h"

namespace rocks {

ScreenCanvasDrawing::ScreenCanvasDrawing(Allocator& allocator) noexcept
    : calls_(allocator), texts_(allocator), shapes_(allocator), images_(allocator),
      brushes_(allocator), characters_(allocator), points_(allocator), vertices_(allocator) {
}

template <class T>
Result<void> ScreenCanvasDrawing::Add(Kind kind, const ui::AffineTransform2D& transform,
                                      Array<T>& list, const T& call) noexcept {
    if (calls_.Size() >= MaxCalls) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize index = list.Size();
    if (auto added = list.TryPushBack(call); !added) {
        return added;
    }

    return calls_.TryPushBack(Call{kind, index, transform});
}

Result<void> ScreenCanvasDrawing::AddText(const ui::AffineTransform2D& transform, StringView text,
                                          Vec2 position,
                                          const ScreenTextOptions& options) noexcept {
    const usize first = characters_.Size();
    if (auto added = characters_.TryAppend(Span<const char>(text.Data(), text.ByteCount()));
        !added) {
        return added;
    }

    return Add(Kind::Text, transform, texts_, TextCall{first, text.ByteCount(), position, options});
}

Result<void> ScreenCanvasDrawing::AddRect(const ui::AffineTransform2D& transform,
                                          const Box2<float>& rect, LinearColor color) noexcept {
    ShapeCall call;
    call.rect = rect;
    call.color = color;
    return Add(Kind::Rect, transform, shapes_, call);
}

Result<void> ScreenCanvasDrawing::AddStroke(const ui::AffineTransform2D& transform,
                                            Span<const Vec2> points, LinearColor color,
                                            float thickness, float dashLength) noexcept {
    ShapeCall call;
    call.first = points_.Size();
    call.count = points.Size();
    call.color = color;
    call.thickness = thickness;
    call.dashLength = dashLength;
    if (auto added = points_.TryAppend(points); !added) {
        return added;
    }

    return Add(Kind::Stroke, transform, shapes_, call);
}

Result<void> ScreenCanvasDrawing::AddTriangles(const ui::AffineTransform2D& transform,
                                               Span<const Vec2> points,
                                               LinearColor color) noexcept {
    ShapeCall call;
    call.first = points_.Size();
    call.count = points.Size();
    call.color = color;
    if (auto added = points_.TryAppend(points); !added) {
        return added;
    }

    return Add(Kind::Triangles, transform, shapes_, call);
}

Result<void> ScreenCanvasDrawing::AddMesh(const ui::AffineTransform2D& transform,
                                          const Image& image, Span<const ScreenVertex> vertices,
                                          ui::PaintBlend blend) noexcept {
    ImageCall call;
    call.image = image;
    call.options.blend = blend;
    call.first = vertices_.Size();
    call.count = vertices.Size();
    if (auto added = vertices_.TryAppend(vertices); !added) {
        return added;
    }

    return Add(Kind::Mesh, transform, images_, call);
}

Result<void> ScreenCanvasDrawing::AddImage(const ui::AffineTransform2D& transform,
                                           const Image& image, const Box2<float>& rect,
                                           const ScreenImageOptions& options) noexcept {
    ImageCall call;
    call.image = image;
    call.rect = rect;
    call.options = options;
    return Add(Kind::Image, transform, images_, call);
}

Result<void> ScreenCanvasDrawing::AddSizedTexture(const ui::AffineTransform2D& transform,
                                                  AssetId texture, Vec2 position, float scale,
                                                  LinearColor color) noexcept {
    ImageCall call;
    call.image.key = ui::UiAssetKey{texture.value};
    call.rect.min = position;
    call.options.color = color;
    call.scale = scale;
    return Add(Kind::SizedTexture, transform, images_, call);
}

Result<void> ScreenCanvasDrawing::AddBrush(const ui::AffineTransform2D& transform,
                                           const ui::Brush& brush, const Box2<float>& rect,
                                           LinearColor color) noexcept {
    return Add(Kind::Brush, transform, brushes_, BrushCall{brush, rect, color});
}

Result<void> ScreenCanvasDrawing::PushClip(const ui::AffineTransform2D& transform,
                                           const Box2<float>& rect) noexcept {
    ShapeCall call;
    call.rect = rect;
    return Add(Kind::PushClip, transform, shapes_, call);
}

Result<void> ScreenCanvasDrawing::PopClip() noexcept {
    // 쌓은 자르기를 되돌리는 것이라 상한을 보지 않는다.
    return calls_.TryPushBack(Call{});
}

bool ScreenCanvasDrawing::DrawsImage(ui::UiAssetKey key) const noexcept {
    for (const ImageCall& call : images_) {
        if (!call.image.key.IsNull() && call.image.key == key) {
            return true;
        }
    }

    return false;
}

void ScreenCanvasDrawing::Replay(ScreenCanvas& canvas) const noexcept {
    for (const Call& call : calls_) {
        canvas.transform_ = call.transform;
        switch (call.kind) {
        case Kind::Text: {
            const TextCall& text = texts_[call.index];
            canvas.DrawText(StringView(characters_.Data() + text.first, text.count), text.position,
                            text.options);
            break;
        }

        case Kind::Rect:
            canvas.FillRect(shapes_[call.index].rect, shapes_[call.index].color);
            break;
        case Kind::Stroke: {
            const ShapeCall& shape = shapes_[call.index];
            canvas.DrawStroke(points_.View().Slice(shape.first, shape.count), shape.color,
                              shape.thickness, shape.dashLength);
            break;
        }

        case Kind::Triangles: {
            const ShapeCall& shape = shapes_[call.index];
            canvas.FillTriangles(points_.View().Slice(shape.first, shape.count), shape.color);
            break;
        }

        case Kind::Mesh: {
            const ImageCall& mesh = images_[call.index];
            const Span<const ScreenVertex> vertices =
                vertices_.View().Slice(mesh.first, mesh.count);
            if (mesh.image.key.IsNull()) {
                canvas.FillTriangles(vertices, mesh.options.blend);
            } else {
                canvas.DrawImageTriangles(mesh.image.key, mesh.image.isMaterial, vertices,
                                          mesh.options.blend);
            }

            break;
        }

        case Kind::Image: {
            const ImageCall& image = images_[call.index];
            canvas.DrawImage(image.image.key, image.image.isMaterial, image.rect, image.options);
            break;
        }

        case Kind::SizedTexture: {
            const ImageCall& image = images_[call.index];
            canvas.DrawTextureAtSize(AssetId{image.image.key.id}, image.rect.min, image.scale,
                                     image.options.color);
            break;
        }

        case Kind::Brush: {
            const BrushCall& brush = brushes_[call.index];
            canvas.DrawBrush(brush.brush, brush.rect, brush.color);
            break;
        }

        case Kind::PushClip:
            if (auto pushed =
                    canvas.target_.list.PushClip(canvas.PlaceOf(shapes_[call.index].rect));
                !pushed) {
                // 자르지 못한 그림은 쓰지 않는다. 쌓은 것은 다음에 목록을 비울 때 사라진다.
                canvas.Note(pushed);
                return;
            }

            break;
        case Kind::PopClip:
            canvas.target_.list.PopClip();
            break;
        }
    }
}

} // namespace rocks
