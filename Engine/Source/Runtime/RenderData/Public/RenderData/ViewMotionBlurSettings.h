#pragma once

#include <Base/Types.h>

// view 하나의 motion blur 품질·방식 설정이다(Docs/Design/Renderer 51.6.2절 PP3 — CVar
// render.motion_blur.* 값, UE r.MotionBlurQuality·r.MotionBlur.*). 렌더러는 view를 만들 때 CVar를
// 읽지 않으므로 호스트가 render::FillViewMotionBlurSettings로 채운다. 기본값은 UE 기본이고 범위는
// 같은 이름 CVar 범위다(ValidateViewDesc가 거부한다).
//
// 사용 예:
//   render::ViewDesc desc;
//   render::FillViewMotionBlurSettings(desc.motionBlurSettings);
namespace rocks::render {

struct ViewMotionBlurSettings {
    // 0이면 motion blur를 끈다. 1–4는 표본 상한 4·8·12·16이다.
    int32 quality = 4;
    // PostMotionBlurSettings::amount에 곱한다([0, 50]).
    float scale = 1.0f;
    // 0 이상이면 PostMotionBlurSettings의 같은 이름 값을 대신한다(−1이면 덮지 않는다).
    float amount = -1.0f;
    float max = -1.0f;
    int32 targetFps = -1;
    // 타일 하나가 따로 다루는 움직임 방향의 수(1·2)다.
    int32 directions = 1;
    // 필터를 두 번 돌려 잡음을 줄인다.
    bool separable = false;
    // 타일 velocity를 늘 그리기로 넓힌다(거짓이면 최대 길이가 3 타일을 넘을 때만).
    bool scatter = false;
    // 표본 상한보다 길게 움직이는 타일을 반해상도로 모은다.
    bool halfResGather = true;
    // 가시화 방식(0 화살표, 1 방향·크기 색, 2 크기 색)과 격자·글자를 그리는가다.
    int32 visualizeMode = 0;
    bool visualizeDebugInformation = true;

    bool operator==(const ViewMotionBlurSettings&) const noexcept = default;
};

} // namespace rocks::render
