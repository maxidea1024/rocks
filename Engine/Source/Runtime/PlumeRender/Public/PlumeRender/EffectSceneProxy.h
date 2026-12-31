#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PlumeRender/PlumeRendererState.h>
#include <PlumeRender/PlumeResourceGroupRange.h>
#include <PlumeRender/PlumeSentMeshKey.h>
#include <World/Materials/SceneMaterialRef.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks {

struct PlumeSystemRuntimeData;

// 효과 컴포넌트 하나의 장면 표현이다(UE FNiagaraSceneProxy — Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.4절). PlumeSceneSubsystem이 Render 상태를 가진 효과 컴포넌트마다
// 하나 가진다.
//
// 수명: PlumeSceneSubsystem이 가진다(옮길 수 있고 복사하지 않는다).
struct EffectSceneProxy {
    explicit EffectSceneProxy(Allocator& allocator) noexcept
        : renderers(allocator), sentMaterials(allocator), sentTextures(allocator),
          sentMeshes(allocator), sentGroups(allocator) {
    }

    // 효과 컴포넌트다(키 — 한 컴포넌트에 표현 하나).
    ObjectHandle component;
    // 장면 입자 행이다. 그릴 수 없으면 null이다(렌더 연결 없음, 숨김이고 그림자·간접 조명 기여도
    // 없음 — WantsRenderScenePrimitive). 연결이 붙거나 숨김·그림자 설정이 바뀌면 장면이 Render
    // 상태를 다시 만들어 다시 정한다. null 행이어도 tick 경계는 컴포넌트에 고친다(Actor 경계).
    RenderPrimitiveId primitive;
    // 지난 tick 알림에서 본 인스턴스 tick 표지다(PlumeSystemInstance::TickSerial — 0은 본 적
    // 없음, 인스턴스가 없을 때도 0). 다르면 tick한 효과다(reset·인스턴스 교체에도 겹치지 않는다).
    uint64 seenTickSerial = 0;
    // 렌더러 상태를 만든 실행 설정이다(컴포넌트 SystemData — 바뀌면 다음 tick 알림에서 다시
    // 만든다). 쥐고 있어 상태가 가리키는 리더·설정이 사라지지 않는다.
    SharedPtr<const PlumeSystemRuntimeData> data;
    // data의 렌더러마다 상태다(10.18.5절 — 실행 설정 rendererDrawOrder 차례, 10.21.2절).
    Array<PlumeRendererState> renderers;
    // renderers 값을 읽은 때의 인스턴스 tick 표지다(0은 읽은 적 없음). 지금 인스턴스의 표지와
    // 다르면(다시 만든 인스턴스가 아직 알림을 받지 않음) 옛 값이라 묶음을 내지 않는다.
    uint64 readTickSerial = 0;
    // 마지막에 받아들여진 행 자원 묶음의 사본이다(10.21.3절 — 다를 때만 SetParticleResources를 다시
    // 부른다). sentGroups는 렌더러 상태마다 묶음이 평평한 세 목록에서 차지하는 범위다(메시 칸은
    // 비교 키 — 10.21.5절). 모두 비었으면 보낸 적 없음이다.
    Array<SceneMaterialRef> sentMaterials;
    Array<AssetId> sentTextures;
    Array<PlumeSentMeshKey> sentMeshes;
    Array<PlumeResourceGroupRange> sentGroups;
    // 행 자원 모으기·보내기 실패를 알렸는가(성공하면 내린다 — 실패가 이어지는 동안 경고 한 줄).
    bool resourcesWarned = false;
    // Mesh 렌더러 메시 목록 풀이 실패를 알렸는가(성공하면 내린다).
    bool meshEntriesWarned = false;
};

} // namespace rocks
