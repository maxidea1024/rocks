#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 광원 컴포넌트의 렌더 장면 접점이다(Docs/Design/Renderer 24.3절 RS1b — UE FSceneInterface의
// AddLight·RemoveLight·UpdateLightTransform·UpdateLightColorAndBrightness 몫). World 모듈은 렌더
// 장면을 모르므로 광원 컴포넌트는 이 접점에 Render 상태를 알리고, 구현(WorldIntegration
// RenderSceneSubsystem)이 프레임 끝에 컴포넌트 값을 읽어 렌더러 변경 목록으로 보낸다.
// World::SetRenderLightScene으로 꽂는다.
//
// 사용 예(광원 컴포넌트 Render 상태):
//   RenderLightScene* scene = GetWorld().GetRenderLightScene();
//   auto added = scene->AddLight(Handle());     // CreateSystemState(Render)
//   scene->MarkLightTransformDirty(light);       // OnTransformUpdated
//   scene->MarkLightValuesDirty(light);          // 색·세기 등 setter
//   scene->RemoveLight(light);                   // DestroySystemState(Render)
//
// 스레드: World의 게임 스레드 전용이다.
class RenderLightScene {
public:
    virtual ~RenderLightScene() = default;

    // component(LightComponentBase 파생)를 장면에 넣는다. 렌더 연결이 없으면 null handle이다(그
    // 광원은 보내지 않는다). component를 다시 빌리지 않는다(Render 상태 생성 중에 불린다). 오류:
    // 할당 실패, 광원 id 상한(CapacityExceeded).
    virtual Result<SlotHandle> AddLight(ObjectHandle component) noexcept = 0;

    // 광원을 뺀다. 모르는 handle은 무동작이다.
    virtual void RemoveLight(SlotHandle light) noexcept = 0;

    // 변환이 바뀌었다(프레임 끝에 최종 변환을 한 번 읽는다). 모르는 handle은 무동작이다.
    virtual void MarkLightTransformDirty(SlotHandle light) noexcept = 0;

    // 색·세기·반경 등 값이 바뀌었다(id를 유지한 채 프레임 끝에 한 번 다시 읽는다). 모르는 handle은
    // 무동작이다.
    virtual void MarkLightValuesDirty(SlotHandle light) noexcept = 0;

    // 반사 capture를 다시 찍으라는 요청이다(Renderer 53.9절 — 값이 같아도 찍는다).
    // immediate는 프레임 예산과 상관없이 찍고, smoothBlend는 옛 내용에서 새 내용으로 서서히
    // 바꾼다. 모르는 handle과 반사 capture가 아닌 항목은 무동작이다.
    virtual void RefreshReflectionCapture(SlotHandle capture, bool immediate,
                                          bool smoothBlend) noexcept = 0;
};

} // namespace rocks
