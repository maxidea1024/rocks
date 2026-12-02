#pragma once

#include <Core/Optional.h>

namespace rocks::ui {

// 히스토그램 칸 정하기다(Docs/Design/UiToolkit 30.3절): count(칸 수) 또는 width(칸 폭) 하나를
// 정한다. min·max는 셀 범위다(둘 다 정하거나 둘 다 비운다 — 비우면 유한한 값의 최소·최대). 범위 밖
// 값은 세지 않는다.
struct HistogramBins {
    usize count = 0;
    double width = 0;
    Optional<double> min{};
    Optional<double> max{};
};

} // namespace rocks::ui
