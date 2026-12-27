#pragma once

// 숫자 칸의 끌기 범위다(Docs/Design/RocksStrata 29장 ST6d12).
namespace rocks::editor {

// low부터 high까지 끈다. 직접 적는 값은 막지 않는다(강제 범위는 필드 메타의 Min·Max다). low가
// high보다 작지 않으면 범위 없는 끌기다.
struct InspectorSliderRange {
    double low = 0.0;
    double high = 0.0;
};

} // namespace rocks::editor
