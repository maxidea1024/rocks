#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <EnginePlume/PlumeRendererKind.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <PlumeRender/PlumeMeshRendererState.h>
#include <PlumeRender/PlumeRendererMaterialState.h>
#include <PlumeRender/PlumeRibbonRendererState.h>
#include <PlumeRender/PlumeSpriteRendererState.h>

namespace rocks {

// 장면 표현이 효과의 렌더러마다 가진 상태다(UE FNiagaraRenderer — Docs/Design/Plume/
// 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4·10.18.5절, 10.21-Pu7eRenderConnection.ko.md
// 10.21.2절). 실행 설정이 바뀌면 다시 만든다. 상태 목록 차례는 실행 설정 rendererDrawOrder다.
// - kind·index: 렌더러 종류와 그 종류 실행 설정 목록(spriteRenderers 등) 안 번호.
// - sprite·ribbon·mesh: Sprite·Ribbon·Mesh 종류별 값(kind가 그 종류일 때만 뜻이 있다).
// - values·userIndices: tick 직후 읽은 입자가 아닌 binding 값과 그 User 번호(리더 차례 — Sprite만
//   읽는다, Ribbon은 입자가 아닌 binding이 없다),
//   usersVersion·usersInstance는 User 번호를 푼 저장소 판과 인스턴스 표지(TickSerial() >> 32 —
//   인스턴스마다 고유, usersResolved가 참일 때만 뜻이 있다). 판은 저장소마다 따로 세므로 인스턴스를
//   다시 만들면 표지로 다시 푼다.
// - enabledValue·enabledUserIndex: enabled binding 값(binding이 없으면 쓰지 않음).
// - visibilityTagValue·visibilityTagUserIndex: 입자가 아닌 보이기 tag binding 값(같음).
// - hasValues: 한 번 이상 읽었다(첫 tick 전에는 묶음을 내지 않는다).
// - tickDeltaSeconds·tickedBuild: 마지막 tick 간격과 그 뒤 첫 장면 build 번호(0은 tick한 적 없음 —
//   지난 build 뒤 tick했을 때만 묶음 deltaSeconds가 그 값, PUD430·PUD435). World 프레임 번호가
//   아니라 build 번호를 쓰는 까닭은 World pause 중에는 Plume tick이 돌지 않아 프레임 번호도
//   그대로이기 때문이다.
// - material: 머티리얼 참조·덮어쓰기 상태(10.18.6절 — Sprite·Ribbon이 푼다, Mesh는 PU7e4).
//
// 수명: EffectSceneProxy가 가진다. 스레드: 게임 lane 전용이다.
struct PlumeRendererState {
    explicit PlumeRendererState(Allocator& allocator) noexcept
        : ribbon(allocator), mesh(allocator), values(allocator), userIndices(allocator),
          material(allocator) {
    }

    PlumeRendererKind kind = PlumeRendererKind::Sprite;
    uint32 index = 0;
    PlumeSpriteRendererState sprite;
    PlumeRibbonRendererState ribbon;
    PlumeMeshRendererState mesh;
    Array<PlumeRendererParameterValue> values;
    Array<int32> userIndices;
    uint32 usersVersion = 0;
    uint64 usersInstance = 0;
    bool usersResolved = false;
    PlumeRendererParameterValue enabledValue;
    int32 enabledUserIndex = -1;
    PlumeRendererParameterValue visibilityTagValue;
    int32 visibilityTagUserIndex = -1;
    bool hasValues = false;
    float tickDeltaSeconds = 0.0f;
    uint64 tickedBuild = 0;
    PlumeRendererMaterialState material;
};

} // namespace rocks
