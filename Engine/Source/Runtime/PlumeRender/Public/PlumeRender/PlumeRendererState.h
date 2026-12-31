#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePixelCoverageMode.h>
#include <Plume/PlumeRendererParameterValue.h>
#include <PlumeRender/PlumeRendererMaterialState.h>
#include <RenderData/RenderParticles.h>

namespace rocks {

// 장면 표현이 효과의 Sprite 렌더러마다 가진 상태다(UE FNiagaraRendererSprites — Docs/Design/Plume/
// 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4·10.18.5절). 실행 설정이 바뀌면 다시 만든다.
// - sprite: 실행 설정 spriteRenderers 안 번호.
// - alignment·facing: Automatic을 푼 값(만들 때 한 번 — UE 생성자와 같은 자리).
// - pixelCoverage: 프로젝트 기본값으로 푼 모드(Automatic이면 머티리얼 blend로 묶음마다 푼다),
//   pixelCoverageBlend는 0–1로 자른 값.
// - values·userIndices: tick 직후 읽은 입자가 아닌 binding 값과 그 User 번호(리더 차례),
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
// - material: 머티리얼 참조·덮어쓰기 상태(10.18.6절).
//
// 수명: EffectSceneProxy가 가진다. 스레드: 게임 lane 전용이다.
struct PlumeRendererState {
    explicit PlumeRendererState(Allocator& allocator) noexcept
        : values(allocator), userIndices(allocator), material(allocator) {
    }

    uint32 sprite = 0;
    render::RenderSpriteAlignment alignment = render::RenderSpriteAlignment::Unaligned;
    render::RenderSpriteFacing facing = render::RenderSpriteFacing::FaceCamera;
    PlumePixelCoverageMode pixelCoverage = PlumePixelCoverageMode::Disabled;
    float pixelCoverageBlend = 0.0f;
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
