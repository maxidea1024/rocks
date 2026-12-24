#pragma once

#include <Base/Types.h>

// view 하나의 motion blur 설정 값이다(Docs/Design/Renderer 51.6.2절 PP3 — UE 5.8
// FPostProcessSettings MotionBlur*, 기본값은 Engine/Private/Scene.cpp).
//
// 사용 예(24 fps 필름처럼 긴 흐림):
//   render::PostSettings post;
//   post.motionBlur.targetFps = 24;
//   post.motionBlur.max = 10.0f;  // 화면 폭의 10%까지
//   desc.post = post;
//   desc.realtimeUpdate = true;   // 거짓이면 그리지 않는다
namespace rocks::render {

struct PostMotionBlurSettings {
    // 흐림 세기다: 셔터가 열린 시간 ÷ 목표 프레임 시간(0이면 끔, 0.5 = 180도 셔터).
    float amount = 0.5f;
    // 가장 긴 흐림이다(화면 폭의 %, [0, 100], 0이면 끔).
    float max = 5.0f;
    // 흐림 길이를 맞추는 프레임 속도다([0, 120]). 0이면 최근 프레임 시간의 이동 평균에 맞춘다.
    int32 targetFps = 30;
    // 화면 폭 비율(%)로 이보다 작은 물체는 자기 움직임 대신 카메라 움직임으로 흐린다(0이면 모두).
    float perObjectSize = 0.0f;

    bool operator==(const PostMotionBlurSettings&) const noexcept = default;
};

} // namespace rocks::render
