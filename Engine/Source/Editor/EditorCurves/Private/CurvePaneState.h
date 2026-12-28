#pragma once

#include "CurveDisplay.h"

#include <Core/Math/Interval.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 곡선 화면 하나의 보기 상태다. 화면을 다시 만들어도 이어지도록 CurveBinding이 쥔다. 저장하지
// 않는다.
struct CurvePaneState {
    bool showsCurves = true;
    bool showsGradient = false;
    // 범위를 맞춘 곡선이다. 보이는 곡선이 이것과 다르면 다시 맞춘다.
    CurveDisplay display = CurveDisplay::None;
    ObjectHandle asset{};
    // 곡선 화면에서 보던 범위다. 비면 키에 맞춘다.
    Optional<Interval<double>> time{};
    Optional<Interval<double>> value{};
    // 곡선이 꺼져 있을 때 그라데이션이 보이는 시간이다. 비면 키에 맞춘다.
    Optional<Interval<double>> gradientTime{};
};

} // namespace rocks::editor
