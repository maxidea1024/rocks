#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 클러스터 밑줄 모양이다(Docs/Design/UiToolkit 27.9절). Dotted는 1 px 칠·빔 무늬다(UE
// "Old/HyperlinkDotted" — 링크 보통 상태, 편집 텍스트 조합 밑줄과 같은 무늬).
enum class LabelUnderline : uint8 {
    None,
    Solid,
    Dotted
};

} // namespace rocks::ui
