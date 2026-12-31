#pragma once

#include <Base/Types.h>

namespace rocks {

// 굽는 중의 미리보기가 어디까지 왔는지다(Docs/Design/Ignis 14.20.7절).
enum class LightBakePreviewState : uint8 {
    // 요청하지 않았거나 굽고 있지 않다.
    Off,
    // 모든 라이트맵의 초벌을 기다린다. 화면은 앞의 조명이다.
    Preparing,
    // 초벌이 다 왔다. 렌더 장면이 텍스처를 준비하는 대로 켠다.
    Ready,
    // 미리보기를 멈췄다. 굽기는 계속한다.
    Stopped,
};

} // namespace rocks
