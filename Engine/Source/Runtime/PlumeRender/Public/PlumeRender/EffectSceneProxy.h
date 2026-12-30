#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

// 효과 컴포넌트 하나의 장면 표현이다(UE FNiagaraSceneProxy — Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.4절). PlumeSceneSubsystem이 Render 상태를 가진 효과 컴포넌트마다
// 하나 가진다. 렌더러별 상태(PlumeRendererState)는 Sprite 묶음 단계(PU6c3)에서 더한다.
struct EffectSceneProxy {
    // 효과 컴포넌트다(키 — 한 컴포넌트에 표현 하나).
    ObjectHandle component;
    // 장면 입자 행이다. 그릴 수 없으면 null이다(렌더 연결 없음, 숨김이고 그림자·간접 조명 기여도
    // 없음 — WantsRenderScenePrimitive). 연결이 붙거나 숨김·그림자 설정이 바뀌면 장면이 Render
    // 상태를 다시 만들어 다시 정한다. null 행이어도 tick 경계는 컴포넌트에 고친다(Actor 경계).
    RenderPrimitiveId primitive;
    // 지난 tick 알림에서 본 인스턴스 tick 표지다(PlumeSystemInstance::TickSerial — 0은 본 적
    // 없음, 인스턴스가 없을 때도 0). 다르면 tick한 효과다(reset·인스턴스 교체에도 겹치지 않는다).
    uint64 seenTickSerial = 0;
};

} // namespace rocks
