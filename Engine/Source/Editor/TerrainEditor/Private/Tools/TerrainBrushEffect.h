#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainBrushInput.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class TerrainChangeSink;

// 붓 누름 하나가 고치는 것이다(Docs/Design/Terrain 8.9.6절): 높이, 구멍, 선택 영역. 자리를 모으고
// 시간을 재고 Transaction을 갖는 일은 TerrainBrushStroke가 한다. 누름마다 하나를 만든다.
//
// 사용 예:
//   auto effect = UniquePtr<TerrainHoleEffect>::TryMake(allocator, target, masks);
//   if (effect) { stroke.Begin(Move(effect.Value()), *hit, modifiers, values, paint, brush); }
class TerrainBrushEffect {
public:
    virtual ~TerrainBrushEffect() = default;

    // undo 메뉴에 보이는 이름이다(문자열 상수).
    virtual StringView Title() const noexcept = 0;

    // input을 한 번 적용한다. 대상의 기록부에 열린 Transaction 안에서 불리고, 바꾸는 것은 모두 그
    // 안에 기록한다. 실패하면 누름 전체가 취소된다.
    virtual Result<void> Apply(const TerrainBrushInput& input,
                               TerrainChangeSink& sink) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
