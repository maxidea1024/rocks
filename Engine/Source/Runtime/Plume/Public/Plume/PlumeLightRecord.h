#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 입자 광원 하나다(UE FSimpleLightEntry + FSimpleLightPerViewEntry — Docs/Design/Plume/
// 10-Renderers/10.16-Pu7cLightGather.ko.md 10.16.4절). PlumeGatherLights가 만들고 렌더러 입자 광원
// 입력(PUR16 — PU7e)이 읽는다.
// - position: sim → world를 마친 월드 위치(cm — PUD233).
// - exponent: 0이면 역제곱 감쇠, 아니면 지수 감쇠의 지수다.
// - lightId·sourcePrimitive: UE FSimpleLightId(lightId는 입자 고유 번호 또는 −1, Emitter 모드는
//   0이고 sourcePrimitive는 소스 primitive 번호).
//
// 수명: 값 타입이다.
struct PlumeLightRecord {
    Vec3d position = Vec3d::Zero();
    Vec3 color = Vec3(0.0f, 0.0f, 0.0f);
    float radius = 0.0f;
    float exponent = 0.0f;
    float inverseExposureBlend = 0.0f;
    float volumetricScattering = 0.0f;
    float specularScale = 1.0f;
    float diffuseScale = 1.0f;
    bool affectTranslucency = false;
    bool allowMegaLights = false;
    bool megaLightsCastShadows = false;
    int32 lightId = -1;
    int32 sourcePrimitive = -1;
};

} // namespace rocks
