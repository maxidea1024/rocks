#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// BoundsCopyComponent가 옮기는 축(copyXBounds, copyYBounds, copyZBounds)을 여러 component에서 함께
// 읽고 쓴다(Docs/Design/VirtualTexture 9.1.1절). axis는 0부터 2까지다. 게임 스레드 전용이다.
//
// 사용 예:
//   check->BindState(... BoundsCopyAxes::Read(world, components, 0) ...);
//   auto written = BoundsCopyAxes::Write(world, history, components, 0, false);
class BoundsCopyAxes {
public:
    static constexpr usize AxisCount = 3;
    static constexpr StringView FieldNames[AxisCount] = {"copyXBounds", "copyYBounds",
                                                         "copyZBounds"};
    static constexpr StringView AxisNames[AxisCount] = {"X", "Y", "Z"};

    // 모두 같으면 그 값, 다르거나 읽지 못한 것이 있으면 Indeterminate다.
    static ui::CheckState Read(World& world, Span<const ObjectHandle> components,
                               usize axis) noexcept;

    // components 모두에 쓴다. 실행 취소 한 단계다. 오류: 다른 편집이 진행 중 Busy, 편집 쓰기의
    // 오류. 실패하면 아무것도 바꾸지 않은 상태다.
    static Result<void> Write(World& world, TransactionHistory& history,
                              Span<const ObjectHandle> components, usize axis,
                              bool copies) noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
