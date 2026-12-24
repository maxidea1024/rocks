#pragma once

namespace rocks::ui {

class CurveSource;

// 그라데이션 하나를 이루는 곡선이다. red·green·blue는 함께 있어야 하고, alpha가 없으면 불투명이다.
// 모두 비우면 보일 것이 없다.
struct GradientSources {
    CurveSource* red = nullptr;
    CurveSource* green = nullptr;
    CurveSource* blue = nullptr;
    CurveSource* alpha = nullptr;
};

} // namespace rocks::ui
