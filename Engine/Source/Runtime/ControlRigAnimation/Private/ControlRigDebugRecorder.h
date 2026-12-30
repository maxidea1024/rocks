#pragma once

#include <Base/Types.h>
#include <ControlRig/RigDebugOutput.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks {

// rig 하나가 마지막 평가에서 그린 것이다(Docs/Design/ControlRig 11.9절). 작업 스레드가 적고, 평가가
// 끝난 뒤 게임 스레드가 읽는다. 자리는 rig의 원점 기준이다. 메모리가 모자라거나 상한을 넘은 것은
// 버린다.
class ROCKS_CONTROLRIGANIMATION_API ControlRigDebugRecorder final : public RigDebugOutput {
public:
    static constexpr usize MaxPoints = 65536;
    static constexpr usize MaxTextBytes = 65536;

    // 점의 무리 하나다. 선이면 점 둘씩 하나다.
    struct Shape {
        Color color;
        // 선이면 cm, 점이면 화면의 픽셀이다.
        float size = 0.0f;
        bool isLines = false;
        uint32 firstPoint = 0;
        uint32 pointCount = 0;
    };

    struct Text {
        uint32 module = 0;
        uint32 node = 0;
        uint32 iteration = 0;
        uint32 firstByte = 0;
        uint32 byteCount = 0;
    };

    explicit ControlRigDebugRecorder(Allocator& allocator) noexcept
        : points_(allocator), shapes_(allocator), texts_(allocator), bytes_(allocator) {
    }

    void Clear() noexcept;

    void DrawLines(Span<const Vec3d> points, const LinearColor& color,
                   double thickness) noexcept override;
    void DrawPoints(Span<const Vec3d> points, const LinearColor& color,
                    double size) noexcept override;
    void Print(uint32 module, uint32 node, uint32 iteration, StringView text) noexcept override;

    Span<const Shape> Shapes() const noexcept {
        return shapes_.View();
    }

    Span<const Vec3d> PointsOf(const Shape& shape) const noexcept {
        return points_.View().Slice(shape.firstPoint, shape.pointCount);
    }

    // 처음 적은 차례다.
    Span<const Text> Texts() const noexcept {
        return texts_.View();
    }

    StringView TextOf(const Text& text) const noexcept {
        return StringView(bytes_.Data() + text.firstByte, text.byteCount);
    }

private:
    void Add(Span<const Vec3d> points, const LinearColor& color, double size,
             bool isLines) noexcept;

    Array<Vec3d> points_;
    Array<Shape> shapes_;
    Array<Text> texts_;
    Array<char> bytes_;
};

} // namespace rocks
