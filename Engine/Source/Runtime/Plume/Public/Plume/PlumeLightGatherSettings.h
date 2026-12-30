#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Plume/PlumeRendererSourceMode.h>

namespace rocks {

// Light 렌더러 설정 가운데 광원 모으기가 읽는 값의 사본이다(PlumeMakeLightGatherSettings — Docs/
// Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.3절). 실행 설정
// PlumeRuntimeLightRenderer.gather가 갖고, 모으기가 자산 객체를 보지 않게 한다.
// - inverseExposureBlend: overrideInverseExposureBlend면 렌더러 값, 아니면 프로젝트 기본값(UE
//   DefaultLightInverseExposureBlend)을 미리 고른 값이다.
// 나머지 필드는 PlumeLightRendererProperties의 같은 이름 필드다.
//
// 수명: 값 타입이다.
struct PlumeLightGatherSettings {
    PlumeRendererSourceMode sourceMode = PlumeRendererSourceMode::Particles;
    bool useInverseSquaredFalloff = true;
    bool affectsTranslucency = false;
    bool allowMegaLights = false;
    bool megaLightsCastShadows = false;
    bool alphaScalesBrightness = false;
    float radiusScale = 1.0f;
    float defaultExponent = 1.0f;
    float specularScale = 1.0f;
    float diffuseScale = 1.0f;
    Vec3 colorAdd = Vec3(0.0f, 0.0f, 0.0f);
    float inverseExposureBlend = 0.0f;
    int32 rendererVisibility = 0;
};

} // namespace rocks
