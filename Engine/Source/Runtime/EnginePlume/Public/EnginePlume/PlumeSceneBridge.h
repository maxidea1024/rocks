#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// 효과 컴포넌트와 렌더 장면 표현을 잇는 interface다(Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.4절 — PUD2). EnginePlume은 렌더 장면을 모르므로 장면 표현 모듈
// (PlumeRender)이 이것을 구현해 PlumeWorldSubsystem::SetSceneBridge로 건다. 전용 서버처럼 장면
// 표현 모듈이 없는 프로세스에는 bridge가 없다.
//
// 사용 예(장면 표현 쪽):
//   class PlumeSceneSubsystem final : public WorldSubsystem, public PlumeSceneBridge { ... };
//   plume->SetSceneBridge(this);   // PostInitialize — Deinitialize에서 nullptr
//
// 수명: bridge는 건 쪽이 뗄 때까지 살아 있어야 한다. 키는 컴포넌트 handle이다(한 컴포넌트에 행
// 하나). 스레드: World 게임 스레드 전용이다.
namespace rocks {

class PlumeSceneBridge {
public:
    virtual ~PlumeSceneBridge() = default;

    // 효과 컴포넌트의 Render 상태를 만든다(장면 표현 하나 — 그릴 수 없으면 행 없이 기억한다).
    // 오류는 Render 상태 실패다.
    virtual Result<void> AddEffect(ObjectHandle component) noexcept = 0;
    // Render 상태를 지운다(행이 없으면 아무것도 하지 않는다).
    virtual void RemoveEffect(ObjectHandle component) noexcept = 0;
    // 컴포넌트 변환이 바뀌었다(다음 packet에 이동).
    virtual void MarkTransformDirty(ObjectHandle component) noexcept = 0;
    // 컴포넌트의 custom primitive data가 바뀌었다(다음 packet에 지금 값 — Docs/Design/Renderer
    // 58.7절).
    virtual void MarkCustomPrimitiveDataDirty(ObjectHandle component) noexcept = 0;
    // 무리 tick이 끝났다(phase 끝 — 장면 표현이 tick한 효과를 찾는다).
    virtual void OnInstancesTicked() noexcept = 0;
    // 효과 하나만 tick했다(solo tick·전진 뒤 — 그 효과만 본다). component는 이미 사라졌을 수 있다
    // (완료 처리기가 지움 — 장면 표현은 모르는 handle을 건너뛴다).
    virtual void OnEffectTicked(ObjectHandle component) noexcept = 0;
};

} // namespace rocks
