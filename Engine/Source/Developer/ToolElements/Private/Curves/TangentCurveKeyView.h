#pragma once

#include <Curves/TangentCurve.h>
#include <ToolElements/Curves/CurveKeyView.h>

namespace rocks::ui {

// 커브의 키를 화면이 읽는 모양으로 바꾼다.
inline CurveKeyView MakeCurveKeyView(CurveKeyHandle handle, const TangentCurveKey& key) noexcept {
    CurveKeyView view;
    view.handle = handle;
    view.time = key.time;
    view.value = key.value;
    view.shape = {
        key.interp,       key.tangentMode,         key.tangentWeight,     key.arriveTangent,
        key.leaveTangent, key.arriveTangentWeight, key.leaveTangentWeight};
    return view;
}

} // namespace rocks::ui
