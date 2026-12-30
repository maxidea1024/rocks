#pragma once

#include <Curves/CurveKeyHandleTable.h>
#include <ToolElements/Curves/CurveKeyShape.h>

namespace rocks::ui {

// 화면이 읽는 키 하나다(CurveSource::ReadKeys).
struct CurveKeyView {
    CurveKeyHandle handle;
    double time = 0;
    double value = 0;
    CurveKeyShape shape;
};

} // namespace rocks::ui
