#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 복사한 키를 붙이는 방식이다(CurveView::Paste — UE ECurveEditorPasteMode와 Relative 플래그).
enum class CurvePasteMode : uint8 {
    // 붙인 첫 키와 마지막 키 사이에 있던 키를 지운다.
    Overwrite,
    // 붙인 키와 시간이 겹친 키만 지운다.
    Merge,
    // Overwrite와 같고, 첫 키의 값을 그 시간이나 그 앞의 가장 가까운 키에 맞춘다.
    Relative,
};

} // namespace rocks::ui
