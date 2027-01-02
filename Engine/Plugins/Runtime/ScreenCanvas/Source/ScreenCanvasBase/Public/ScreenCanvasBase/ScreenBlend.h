#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 그린 색을 뒤의 화면과 섞는 방법이다(ui::PaintBlend의 Sparks 모양 — Docs/Design/ScreenCanvas
// 5.3절). Modulate와 AlphaHoldout은 HDR 출력에서 뒤의 장면에 닿지 않는다.
ROCKS_ENUM(ScriptType)
enum class ScreenBlend : uint8 {
    Translucent,
    // 텍스처의 알파를 읽지 않는다.
    Opaque,
    Additive,
    Modulate,
    // 색에 알파가 이미 곱해진 텍스처에 쓴다.
    AlphaComposite,
    // 뒤의 색을 알파만큼 지운다.
    AlphaHoldout
};

} // namespace rocks
