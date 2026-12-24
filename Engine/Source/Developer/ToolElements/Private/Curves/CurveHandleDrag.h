#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <ToolElements/Curves/CurveSelection.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveSpace.h>

namespace rocks::ui {

// 고른 접선 손잡이 여럿을 함께 끄는 동안의 처음 값이다(Docs/Design/UiToolkit 53.12.5절 규칙 2 — UE
// FCurveEditorDragOperation_Tangent). 되돌리기 묶음은 부르는 쪽이 연다. 움직임마다 처음 모양에서
// 다시 풀므로 오차가 쌓이지 않는다.
//
// 사용 예:
//   (void)drag.AddCurve(id, source, space, keys, selection);
//   (void)drag.Move(0, space, pixels, false, false);
//   (void)drag.Finish();                            // 또는 drag.Cancel()
class CurveHandleDrag {
public:
    explicit CurveHandleDrag(Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept;
    usize CurveCount() const noexcept;
    CurveId CurveAt(usize index) const noexcept;

    // 고른 손잡이와 그 키의 지금 모양을 기억한다. source는 끝날 때까지 빌린다. keys는 그 곡선의
    // 모든 키다. 고른 손잡이가 없으면 더하지 않는다.
    Result<void> AddCurve(CurveId curve, CurveSource& source, const CurveSpace& space,
                          Span<const CurveKeyView> keys, const CurveSelection& selection) noexcept;
    // 한 곡선의 손잡이를 누른 자리에서 pixels만큼 끈 모양으로 바꾼다(Interactive). keepLength와
    // keepDirection은 SolveCurveHandle과 같다. 오류는 CurveSource::EditKeys와 같다.
    Result<void> Move(usize index, const CurveSpace& space, Vec2 pixels, bool keepLength,
                      bool keepDirection) noexcept;
    // 마지막 모양을 Final로 쓴다.
    Result<void> Finish() noexcept;
    // 모든 키를 처음 모양으로 돌린다. 한 곡선이 실패해도 나머지는 돌리고 첫 오류를 돌려준다.
    Result<void> Cancel() noexcept;
    void Clear() noexcept;

private:
    struct Handle {
        bool arrive = false;
        bool leave = false;
        // 바로 앞 움직임의 손잡이 자리다.
        Vec2 lastArrive{};
        Vec2 lastLeave{};
    };

    struct Group {
        explicit Group(Allocator& allocator) noexcept
            : start(allocator), handles(allocator), last(allocator) {
        }

        CurveId curve = CurveId::None;
        CurveSource* source = nullptr;
        Array<CurveKeyView> start;
        Array<Handle> handles;
        Array<CurveKeyEdit> last;
        bool moved = false;
    };

    Allocator& allocator_;
    Array<Group> groups_;
};

} // namespace rocks::ui
