#pragma once

#include <Curves/CurveKeyHandleTable.h>
#include <ToolElements/Curves/GradientStopKind.h>

namespace rocks::ui {

// 그라데이션 편집기에 보이는 정지점 하나다(UE FGradientStopMark).
struct GradientStopMark {
    GradientStopKind kind = GradientStopKind::Color;
    double time = 0;
    // Color면 R·G·B 순서이고, Opacity면 첫 칸만 쓴다.
    CurveKeyHandle keys[3]{};

    usize KeyCount() const noexcept {
        return kind == GradientStopKind::Color ? 3 : 1;
    }

    // 시간과 상관없이 같은 키의 정지점인지다.
    bool SameKeys(const GradientStopMark& other) const noexcept {
        return kind == other.kind && keys[0] == other.keys[0] && keys[1] == other.keys[1] &&
               keys[2] == other.keys[2];
    }
};

} // namespace rocks::ui
