#pragma once

#include <Curves/CurveKeyHandleTable.h>

namespace rocks::ui {

// 키 하나의 새 시간과 값이다(CurveSource::MoveKeys).
struct CurveKeyMove {
    CurveKeyHandle handle;
    double time = 0;
    double value = 0;
};

} // namespace rocks::ui
