#pragma once

#include <Core/Containers/Array.h>
#include <ToolElements/Curves/CurveKeyMove.h>
#include <ToolElements/Curves/CurveKeyView.h>
#include <ToolElements/Curves/CurveSource.h>

namespace rocks::ui {

// 곡선 하나의 있는 키를 옮기고, 모양을 바꾸고, 지우는 일이다(CurveView::ApplyKeyChanges). 이
// 순서로 한다.
struct CurveKeyChange {
    CurveKeyChange(Allocator& allocator, CurveSource& target) noexcept
        : source(&target), before(allocator), moves(allocator), shapes(allocator),
          remove(allocator) {
    }

    CurveSource* source = nullptr;
    // 옮기거나 모양을 바꿀 키의 지금 값이다. 실패하면 여기로 돌아간다.
    Array<CurveKeyView> before;
    Array<CurveKeyMove> moves;
    // 모양만 쓴다(시간과 값은 보지 않는다).
    Array<CurveKeyView> shapes;
    Array<CurveKeyHandle> remove;
};

} // namespace rocks::ui
