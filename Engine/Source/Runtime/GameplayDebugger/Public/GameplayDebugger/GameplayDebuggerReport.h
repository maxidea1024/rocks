#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerLine.h>
#include <GameplayDebugger/GameplayDebuggerShape.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks {

// 보고서 하나에 넣는 도형의 상한이다(넘으면 넣지 않는다). navmesh 항목의 tile 아홉 칸이 들어간다.
inline constexpr usize GameplayDebuggerMaxShapes = 16384;

// 디버거의 항목 하나가 채우는 값이다(Docs/Design/GameplayDebugger 3.1절). 줄, 도형, 월드 글자를
// 모으기만 하고 그리지 않는다. 자리가 잡힌 뒤에는 매 프레임 다시 채워도 할당하지 않는다.
//
// 도형에는 글을 붙일 수 있다. 글은 도형의 가운데에 도형과 같은 색으로 뜬다. 유한하지 않은 값, 0
// 이하의 반지름이면 도형도 글도 넣지 않는다. 길이의 단위는 cm다.
//
// 사용 예:
//   out.Line().Text("Speed: ").Value(speed);
//   out.AddArrow(location, location + velocity, Color::Green());
//   out.AddPoint(goal, 25.0f, Color::Yellow(), "goal");
class ROCKS_GAMEPLAYDEBUGGER_API GameplayDebuggerReport {
public:
    explicit GameplayDebuggerReport(Allocator& allocator) noexcept;

    GameplayDebuggerReport(const GameplayDebuggerReport&) = delete;
    GameplayDebuggerReport& operator=(const GameplayDebuggerReport&) = delete;

    // 새 줄을 시작한다. 아무것도 붙이지 않으면 빈 줄이다.
    GameplayDebuggerLine Line() noexcept;

    // 나란한 단이다(DebugTextBatch와 같다). x는 픽셀이다.
    void BeginColumns(float x) noexcept;
    void BeginColumn(float x) noexcept;
    void EndColumns() noexcept;

    void AddPoint(const Vec3d& center, float radius, Color color, StringView text = {}) noexcept;
    void AddSegment(const Vec3d& start, const Vec3d& end, Color color,
                    StringView text = {}) noexcept;
    void AddArrow(const Vec3d& start, const Vec3d& end, Color color, StringView text = {}) noexcept;
    // halfExtent는 상자의 반 크기다.
    void AddBox(const Vec3d& center, const Vec3d& halfExtent, const Quatd& rotation, Color color,
                StringView text = {}) noexcept;
    // 축이 +Z다.
    void AddCylinder(const Vec3d& center, float radius, float halfHeight, Color color,
                     StringView text = {}) noexcept;
    // rotation의 +Z가 축이다. halfHeight에는 반구가 들어 있다.
    void AddCapsule(const Vec3d& center, float radius, float halfHeight, const Quatd& rotation,
                    Color color, StringView text = {}) noexcept;
    // 꼭짓점에서 direction으로 벌어진다. 방향을 가리키는 표시에 쓴다. direction은 길이가 0이 아니면
    // 된다.
    void AddCone(const Vec3d& apex, const Vec3d& direction, float length, Color color,
                 StringView text = {}) noexcept;
    // normal은 길이가 0이 아니면 된다.
    void AddCircle(const Vec3d& center, const Vec3d& normal, float radius, Color color,
                   StringView text = {}) noexcept;
    // 볼록 다각형을 채운다. vertices는 둘레의 차례이고 셋 이상이다.
    void AddPolygon(Span<const Vec3d> vertices, Color color, StringView text = {}) noexcept;

    // 월드 글자다. 자리가 글자의 왼쪽 위다.
    void AddLabel(const Vec3d& location, StringView text, Color color) noexcept;
    // 자리 바로 위에 글자를 가운데 맞춘다. 머리 위 이름에 쓴다.
    void AddLabelAbove(const Vec3d& location, StringView text, Color color) noexcept;

    // 줄과 월드 글자다. 도형에 붙인 글도 월드 글자다.
    const DebugTextBatch& Texts() const noexcept {
        return texts_;
    }

    Span<const GameplayDebuggerShape> Shapes() const noexcept {
        return shapes_.View();
    }

    Span<const Vec3d> VerticesOf(const GameplayDebuggerShape& shape) const noexcept;

    bool IsEmpty() const noexcept {
        return texts_.IsEmpty() && shapes_.IsEmpty();
    }

    // 항목이 보일 것을 다 모으지 못했다고 알린다. 화면에 (incomplete)가 붙는다. 할당에 실패해
    // 목록이 짧아졌을 때 부른다.
    void MarkIncomplete() noexcept {
        incomplete_ = true;
    }

    // 상한이나 할당 실패로 넣지 못한 것이 있거나 MarkIncomplete를 불렀다. Clear가 지운다.
    bool IsIncomplete() const noexcept {
        return incomplete_ || texts_.IsIncomplete();
    }

    void Clear() noexcept;

private:
    // 도형을 넣고 textLocation에 글을 붙인다.
    void Push(const GameplayDebuggerShape& shape, const Vec3d& textLocation,
              StringView text) noexcept;

    DebugTextBatch texts_;
    Array<GameplayDebuggerShape> shapes_;
    Array<Vec3d> vertices_;
    bool incomplete_ = false;
};

} // namespace rocks
