#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 터치 조작 에셋의 진단 종류다(TouchControlsAsset::Diagnose — Docs/Design/TouchInput.ko.md 5.3절).
enum class TouchControlsDiagnosticKind : uint8 {
    // 읽지 못하는 키 이름(그 키는 보내지 않는다).
    UnknownKey,
    // 보낼 수 없는 종류의 키(마우스·터치·제스처·2D 스틱 — 그 키는 보내지 않는다).
    UnsupportedKey,
    // 버튼에 쓴 altKey(쓰이지 않는다).
    UnusedAltKey,
    // mainKey가 빈 버튼(아무것도 보내지 않는다).
    ButtonWithoutKey,
    // 상호작용 크기가 0이라 닿을 수 없는 컨트롤.
    NoInteractionArea,
    // 배경 크기가 0이라 값이 늘 0인 스틱.
    NoStickRange
};

} // namespace rocks::ui
