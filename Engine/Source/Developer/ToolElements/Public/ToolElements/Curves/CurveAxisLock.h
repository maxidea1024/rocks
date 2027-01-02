#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 키를 끌 때 움직일 축이다(CurveView::SetAxisLock — UE ECurveEditorSnapAxis).
enum class CurveAxisLock : uint8 {
    // 둘 다 움직인다.
    None,
    // 시간만 움직인다(UE X Only).
    Time,
    // 값만 움직인다(UE Y Only).
    Value,
};

} // namespace rocks::ui
