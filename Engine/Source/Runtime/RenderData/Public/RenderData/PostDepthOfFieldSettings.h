#pragma once

#include <Base/Types.h>

// view 하나의 피사계 심도(DOF) 설정 값이다(Docs/Design/Renderer 51.5.2절 PP2 — UE 5.8
// FPostProcessSettings DepthOfField*, 기본값은 Engine/Private/Scene.cpp:606–636). 조리개 값
// (f-stop)은 노출과 함께 쓰는 PostSettings::cameraFstop이다(UE DepthOfFieldFstop 하나).
//
// 사용 예(3 m 앞에 초점, 얕은 심도):
//   render::PostSettings post;
//   post.cameraFstop = 1.8f;
//   post.depthOfField.focalDistance = 300.0f;  // cm
//   desc.post = post;
namespace rocks::render {

// 렌즈 통 끝에 붙는 matte box의 가림판 하나다(UE FMatteBoxFlag — 51.5.10절). 밝은 점의 흐림 모양을
// 그쪽에서 잘라 낸다.
struct PostMatteBoxFlag {
    // 렌즈 축과 이루는 각(도, −90–90)이다. 0이면 축과 나란하고, 음수면 안쪽으로 기운다.
    float pitch = 0.0f;
    // 렌즈 축을 도는 각(도)이다. 카메라가 보는 방향으로 0이면 왼쪽, 90이면 위쪽 판이다.
    float roll = 0.0f;
    // 판 길이(cm)다. 0이면 그 판이 없다.
    float length = 0.0f;
};

struct PostDepthOfFieldSettings {
    static constexpr uint32 MaxMatteBoxFlags = 3;

    // DOF를 켜는가다(UE DepthOfFieldEnabled). 켜도 focalDistance와 depthBlurRadius가 모두 0이면
    // 그리지 않는다.
    bool enabled = true;
    // 초점 거리(cm — 0이면 초점 흐림이 없다)다.
    float focalDistance = 0.0f;
    // 가장 큰 조리개의 f-stop이다(날 곡률을 정한다 — 0이면 곧은 날).
    float minFstop = 1.2f;
    // 조리개 날 수(4–16으로 자른다)다.
    int32 bladeCount = 5;
    // 센서 폭(mm)과 anamorphic squeeze 비율이다.
    float sensorWidth = 24.576f;
    float squeezeFactor = 1.0f;
    // 거리 흐림이다: 반경이 절반이 되는 거리(km)와 최대 반경(1920 폭 픽셀)이다.
    float depthBlurAmount = 1.0f;
    float depthBlurRadius = 0.0f;
    // 머리카락 깊이를 쓰는가다(UE DepthOfFieldUseHairDepth — 머리카락 렌더링이 생기면 쓴다).
    bool useHairDepth = false;
    // Petzval 소용돌이 bokeh의 세기·감쇠 지수와 제외 사각형(반 크기·모서리 반경 — UV)이다다.
    // 세기는 −10–10으로, 지수는 0–100으로 자른다. 양수면 흐림 모양이 화면 가운데를 보는 방향으로,
    // 음수면 그에 수직인 방향으로 좁아진다. 제외 사각형 안은 그대로다.
    float petzvalBokeh = 0.0f;
    float petzvalBokehFalloff = 1.0f;
    float petzvalExclusionBoxExtents[2] = {0.0f, 0.0f};
    float petzvalExclusionBoxRadius = 0.0f;
    // 렌즈 모델이 쓰는 화면 비의 배율이다.
    float aspectRatioScalar = 1.0f;
    // 렌즈 통의 반경·길이(cm — 길이 0이면 통 가림이 없다)와 가림판이다. 반경은 조리개보다 늘 크게
    // 올린다. 통과 가림판은 흩뿌리는 밝은 점만 가린다.
    float barrelRadius = 5.0f;
    float barrelLength = 0.0f;
    PostMatteBoxFlag matteBoxFlags[MaxMatteBoxFlags];
    // 모바일 Gaussian DOF 값이다. Rocks는 desktop 경로만 그리므로 설정 섞기(PP6)가 잃지 않게 값만
    // 둔다.
    float focalRegion = 0.0f;
    float nearTransitionRegion = 300.0f;
    float farTransitionRegion = 500.0f;
    float scale = 0.0f;
    float nearBlurSize = 15.0f;
    float farBlurSize = 15.0f;
    bool mobileHqGaussian = false;
    // 옛 bokeh DOF 값이다(UE도 desktop 경로에서 읽지 않는다 — 값만 둔다).
    float occlusion = 0.4f;
    float skyFocusDistance = 0.0f;
    float vignetteSize = 200.0f;
};

} // namespace rocks::render
