#pragma once

#include <Config/CVar.h>

// 후처리 프로젝트 기본값 CVar다(Docs/Design/Renderer 51.9.4절). 정의·등록은
// WorldIntegrationSettings.cpp, 읽기는 PostProcessDefaults.cpp다.
namespace rocks::post_process_default_settings {

extern CVar<bool> BloomVar;
extern CVar<bool> AmbientOcclusionVar;
extern CVar<bool> AutoExposureVar;
extern CVar<int32> AutoExposureMethodVar;
extern CVar<float> AutoExposureBiasVar;
extern CVar<bool> MotionBlurVar;
extern CVar<bool> LensFlareVar;
extern CVar<float> LocalExposureHighlightContrastVar;
extern CVar<float> LocalExposureShadowContrastVar;

} // namespace rocks::post_process_default_settings
