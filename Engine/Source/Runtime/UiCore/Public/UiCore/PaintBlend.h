#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 그린 색을 대상과 섞는 방법이다(Docs/Design/ScreenCanvas 5.3절 — UE ESimpleElementBlendMode). 모두
// 불투명도를 따른다. 아래에서 c는 텍스처 색 × 정점 색, a는 그 알파, v는 정점 알파다.
//
// Modulate와 AlphaHoldout은 UI가 그려지는 대상에 이미 있는 색에만 듣는다. UI를 투명한 층에 따로
// 그려 합치는 출력(HDR)에서는 뒤의 장면에 닿지 않는다.
enum class PaintBlend : uint8 {
    // c × a + 대상 × (1 - a)
    Translucent,
    // c × v + 대상 × (1 - v). 텍스처의 알파를 읽지 않는다.
    Opaque,
    // c × a + 대상. 대상의 알파는 그대로다.
    Additive,
    // 대상 × (1 - a + c × a). 대상의 알파는 그대로다.
    Modulate,
    // c × v + 대상 × (1 - a). 색에 알파가 이미 곱해진 텍스처에 쓴다.
    AlphaComposite,
    // 대상 × (1 - a). 대상의 알파도 같은 비율로 준다.
    AlphaHoldout
};

inline constexpr uint32 PaintBlendCount = static_cast<uint32>(PaintBlend::AlphaHoldout) + 1;

} // namespace rocks::ui
