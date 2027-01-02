#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::editor {

// 도구가 켜진 동안의 변경 하나다(Docs/Design/MeshModeling 2.4절 — UE FToolCommandChange).
// 미리 보는 메시의 변경뿐 아니라 고른 면, 제어점처럼 도구만 아는 것도 담는다. 도구가 끝나면 세션이
// 기록부에서 떼며 부순다. 그래서 도구의 멤버를 참조로 쥐어도 된다.
//
// 사용 예:
//   class PointMove final : public MeshToolChange {
//       Result<void> Apply() noexcept override { points_[at_] = after_; return ...; }
//       Result<void> Revert() noexcept override { points_[at_] = before_; return ...; }
//       usize ByteSize() const noexcept override { return sizeof(*this); }
//       ...
//   };
//   (void)context.Record(Move(change), Loc("MeshTool.Warp.MovePoint", "Move Point"));
class MeshToolChange {
public:
    virtual ~MeshToolChange() = default;

    // 다시 한다. 이미 한 채로 기록되므로 처음에는 불리지 않는다. 실패하면 아무것도 바꾸지 않는다.
    virtual Result<void> Apply() noexcept = 0;
    // 되돌린다. 실패하면 아무것도 바꾸지 않는다.
    virtual Result<void> Revert() noexcept = 0;
    // 쥔 byte다. 기록부의 예산에 센다.
    virtual usize ByteSize() const noexcept = 0;
};

} // namespace rocks::editor
