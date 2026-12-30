#include "ControlRigDebugRecorder.h"

namespace rocks {

void ControlRigDebugRecorder::Clear() noexcept {
    points_.Clear();
    shapes_.Clear();
    texts_.Clear();
    bytes_.Clear();
}

void ControlRigDebugRecorder::DrawLines(Span<const Vec3d> points, const LinearColor& color,
                                        double thickness) noexcept {
    Add(points, color, thickness, true);
}

void ControlRigDebugRecorder::DrawPoints(Span<const Vec3d> points, const LinearColor& color,
                                         double size) noexcept {
    Add(points, color, size, false);
}

void ControlRigDebugRecorder::Add(Span<const Vec3d> points, const LinearColor& color, double size,
                                  bool isLines) noexcept {
    if (points.IsEmpty() || points.Size() > MaxPoints - points_.Size()) {
        return;
    }

    Shape shape;
    shape.color = color.ToSRGB();
    shape.size = static_cast<float>(size);
    shape.isLines = isLines;
    shape.firstPoint = static_cast<uint32>(points_.Size());
    shape.pointCount = static_cast<uint32>(points.Size());
    if (shapes_.TryPushBack(shape) && !points_.TryAppend(points)) {
        (void)shapes_.TryPopBack();
    }
}

void ControlRigDebugRecorder::Print(uint32 module, uint32 node, uint32 iteration,
                                    StringView text) noexcept {
    if (text.ByteCount() > MaxTextBytes - bytes_.Size()) {
        return;
    }

    Text entry;
    entry.module = module;
    entry.node = node;
    entry.iteration = iteration;
    entry.firstByte = static_cast<uint32>(bytes_.Size());
    entry.byteCount = static_cast<uint32>(text.ByteCount());
    if (!bytes_.TryAppend(Span<const char>(text.Data(), text.ByteCount()))) {
        return;
    }

    for (Text& known : texts_) {
        if (known.module == module && known.node == node && known.iteration == iteration) {
            known = entry;
            return;
        }
    }

    (void)texts_.TryPushBack(entry);
}

} // namespace rocks
