#pragma once

#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

// 볼륨·카메라가 고르지 않은 후처리의 프로젝트 기본값이다(UE r.DefaultFeature.* —
// Docs/Design/Renderer 51.9.4절). CVar render.default.*이고 구성원 기본값이 그 CVar 기본값이다.
struct PostProcessDefaultFeatures {
    // render.default.bloom — 끄면 bloom 세기가 0이다.
    bool bloom = true;
    // render.default.ambient_occlusion — 끄면 AO 세기가 0이다.
    bool ambientOcclusion = true;
    // render.default.auto_exposure — 끄면 최소·최대 밝기가 같아 노출이 움직이지 않는다.
    bool autoExposure = true;
    // render.default.auto_exposure.method — autoExposure가 켜졌을 때만 쓴다.
    AutoExposureMethod autoExposureMethod = AutoExposureMethod::Histogram;
    // render.default.auto_exposure.bias
    float autoExposureBias = 1.0f;
    // render.default.motion_blur — 끄면 motion blur 양이 0이다.
    bool motionBlur = true;
    // render.default.lens_flare — 끄면 lens flare 세기가 0이다.
    bool lensFlare = false;
    // render.default.local_exposure.highlight_contrast·shadow_contrast — [0, 1]로 자른다.
    float localExposureHighlightContrast = 1.0f;
    float localExposureShadowContrast = 1.0f;
};

// CVar에서 읽는다. 설정 문맥이 묶이지 않은 스레드(설정 없이 장면을 만드는 시험·도구)는 기본값이다.
// 스레드: 설정 문맥이 묶인 스레드(보통 게임 스레드).
ROCKS_WORLDINTEGRATION_API PostProcessDefaultFeatures ReadPostProcessDefaultFeatures() noexcept;

// 볼륨 섞기를 시작할 설정을 만든다(UE FSceneView::StartFinalPostprocessSettings의 프로젝트 설정
// 부분). 값은 늘 채우고, override 표지는 구성원 기본값과 다른 기능만 켠다. 그래서 프로젝트가 바꾼
// 값만 호스트 값을 덮는다. extendedLuminanceRange는 밝기
// 단위다(ViewDesc::exposureSettings.extendLuminanceRange — 참이면 EV100, 거짓이면 휘도).
//
// 사용 예:
//   const PostProcessSettings defaults =
//       MakePostProcessDefaults(ReadPostProcessDefaultFeatures(), true);
//
// 스레드: 순수 함수다.
ROCKS_WORLDINTEGRATION_API PostProcessSettings MakePostProcessDefaults(
    const PostProcessDefaultFeatures& features, bool extendedLuminanceRange) noexcept;

} // namespace rocks
