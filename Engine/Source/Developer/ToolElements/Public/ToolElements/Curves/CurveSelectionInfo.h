#pragma once

#include <Core/Optional.h>
#include <Curves/CurveTypes.h>

namespace rocks::ui {

// 곡선 화면에서 고른 키들의 공통 값이다(CurveView::SelectionInfo). 도구 막대의 체크 표시와 숫자
// 칸이 읽는다. 값이 서로 다르면 그 칸이 비어 있다.
struct CurveSelectionInfo {
    // 고른 키의 수다(손잡이만 고른 키도 센다).
    usize keyCount = 0;
    // 고칠 수 있는 곡선의 키가 하나라도 있는지다.
    bool editable = false;
    // 고칠 수 있는 곡선 보간 키가 하나라도 있는지다.
    bool hasTangents = false;
    // 시간을 한 값으로 정할 수 있는지다. 한 곡선에서 둘 이상 골랐으면 키가 겹치므로 거짓이다.
    bool timeEditable = false;
    // 고칠 수 있는 곡선 보간 키가 모두 가중 접선인지다.
    bool weighted = false;
    Optional<CurveInterp> interp{};
    // 모두 곡선 보간이고 접선 방식이 같을 때만 있다.
    Optional<CurveTangentMode> tangentMode{};
    Optional<double> time{};
    Optional<double> value{};
};

} // namespace rocks::ui
