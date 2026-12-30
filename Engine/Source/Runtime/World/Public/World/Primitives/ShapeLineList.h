#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// world 공간의 선 하나다. thickness 0은 1픽셀 선이다.
struct ShapeLine {
    Vec3d start;
    Vec3d end;
    Color color;
    float thickness = 0.0f;
    // 앞에 있는 물체에 가리지 않는지다.
    bool isForeground = false;
};

// 모양을 그리는 축 셋이다. 길이가 1이 아니면 모양이 그만큼 커진다.
struct ShapeAxes {
    Vec3d x = Vec3d(1.0, 0.0, 0.0);
    Vec3d y = Vec3d(0.0, 1.0, 0.0);
    Vec3d z = Vec3d(0.0, 0.0, 1.0);

    // 회전만 있는 축이다.
    static ShapeAxes FromRotation(const Quatd& rotation) noexcept {
        return ShapeAxes{rotation.RotateVector(Vec3d(1.0, 0.0, 0.0)),
                         rotation.RotateVector(Vec3d(0.0, 1.0, 0.0)),
                         rotation.RotateVector(Vec3d(0.0, 0.0, 1.0))};
    }
};

// 상자, 구, 캡슐, 원뿔의 모양을 world 공간의 선으로 만들어 모은다. 모양 컴포넌트와, 에디터에서 고른
// 컴포넌트의 범위(SceneComponent::AppendEditorSelectionLines)를 그릴 때 쓴다. 변 수와 선의 배치는
// UE PrimitiveDrawingUtils.cpp(DrawOrientedWireBox, DrawWireSphereAutoSides, DrawWireCapsule,
// DrawWireSphereCappedCone)와 같다. 길이는 cm다.
//
// 할당에 실패하면 그 뒤의 선은 버리고 HasFailed가 참이다. 부르는 쪽은 다 넣은 뒤 한 번만 본다.
//
// 사용 예:
//   ShapeLineList lines(allocator);
//   lines.AddSphere(center, ShapeAxes{}, 400.0, Color::Yellow());
//   if (lines.HasFailed()) { return Result<void>::Failure(ErrorCode::OutOfMemory); }
//   for (const ShapeLine& line : lines.Lines()) { ... }
//
// 수명: allocator는 이 객체보다 오래 산다. 한 스레드에서만 쓴다.
class ROCKS_WORLD_API ShapeLineList final {
public:
    explicit ShapeLineList(Allocator& allocator) noexcept : lines_(allocator) {
    }

    ShapeLineList(const ShapeLineList&) = delete;
    ShapeLineList& operator=(const ShapeLineList&) = delete;

    void AddLine(const Vec3d& start, const Vec3d& end, Color color,
                 float thickness = 0.0f) noexcept;
    // 값을 모두 정한 선이다. 가리지 않는 선은 이것으로 넣는다.
    void Add(const ShapeLine& line) noexcept;
    // x, y 평면의 호다. 각도(라디안)는 x에서 y 쪽으로 startAngle부터 startAngle + span까지다.
    void AddArc(const Vec3d& center, const Vec3d& x, const Vec3d& y, double radius, int32 sides,
                double startAngle, double span, Color color, float thickness = 0.0f) noexcept;
    // toWorld 공간에서 원점이 중심인 상자의 모서리 열둘이다. 이동과 scale도 따른다.
    void AddBox(const Mat4d& toWorld, const Vec3d& halfExtent, Color color,
                float thickness = 0.0f) noexcept;
    // 세 축 평면의 원 셋이다.
    void AddSphere(const Vec3d& center, const ShapeAxes& axes, double radius, Color color,
                   float thickness = 0.0f) noexcept;
    // z축으로 선 캡슐이다. halfHeight는 양 끝의 반구까지 든 반 높이다. 반경이 더 크면 반 높이로
    // 자른다. sides는 원의 변 수다(0이면 구처럼 반경으로 정한다).
    void AddCapsule(const Vec3d& center, const ShapeAxes& axes, double radius, double halfHeight,
                    Color color, float thickness = 0.0f, int32 sides = 0) noexcept;
    // 꼭짓점이 origin이고 x축으로 벌어지는 원뿔이다. 끝은 길이가 반경인 구면이다. 반각(도)은
    // 0–180이다. 90을 넘으면 뒤쪽까지 감싼다.
    void AddCappedCone(const Vec3d& origin, const ShapeAxes& axes, double length,
                       double halfAngleDegrees, Color color, float thickness = 0.0f) noexcept;

    Span<const ShapeLine> Lines() const noexcept {
        return lines_.View();
    }

    // 할당에 실패해 빠진 선이 있는가다. Clear가 되돌린다.
    bool HasFailed() const noexcept {
        return failed_;
    }

    // 선을 비운다(잡은 메모리는 둔다).
    void Clear() noexcept {
        lines_.Clear();
        failed_ = false;
    }

private:
    Array<ShapeLine> lines_;
    bool failed_ = false;
};

} // namespace rocks
