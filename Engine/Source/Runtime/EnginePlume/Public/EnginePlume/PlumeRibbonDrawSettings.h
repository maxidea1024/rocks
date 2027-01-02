#pragma once

#include <Base/Types.h>
#include <Plume/PlumeRendererMotionVectorSetting.h>
#include <Plume/PlumeRibbonDrawDirection.h>
#include <Plume/PlumeRibbonFacingMode.h>

namespace rocks {

// 실행 설정이 복사해 가진 Ribbon 렌더러의 그리기 설정이다(Docs/Design/Plume/10-Renderers/
// 10.21-Pu7eRenderConnection.ko.md 10.21.2절 — 저장 값 그대로, 렌더러 객체를 프레임 사이에 빌리지
// 않는다). 값은 PlumeRibbonRendererProperties의 같은 이름 필드다.
// - includeInHitProxy: 편집 데이터가 없는 빌드에서는 참이다(UE 쿠킹 기본값 — Sprite와 같다).
// - motionVectorSetting: 렌더러 공통 필드(UE MotionVectorSetting, NR:346 — Disable이면 묶음이
//   velocity를 쓰지 않는다, PUD468).
//
// 사용 예:
//   const PlumeRibbonDrawSettings& draw = data.ribbonRenderers[0].draw;
//   batch.ribbon.castShadows = draw.castShadows;
//
// 수명: 값 타입이다.
struct PlumeRibbonDrawSettings {
    PlumeRibbonFacingMode facingMode = PlumeRibbonFacingMode::Screen;
    PlumeRibbonDrawDirection drawDirection = PlumeRibbonDrawDirection::FrontToBack;
    bool castShadows = true;
    bool includeInHitProxy = true;
    bool useGeometryNormals = true;
    PlumeRendererMotionVectorSetting motionVectorSetting =
        PlumeRendererMotionVectorSetting::AutoDetect;
};

} // namespace rocks
