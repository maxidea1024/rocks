#pragma once

#include "TexturePreviewLaneRenderer.h"

#include <Core/Memory/Allocator.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/SceneLaneRenderer.h>
#include <Task/WorkerScheduler.h>
#include <UiRender/UiLaneRenderer.h>

namespace rocks::editor {

// 에디터 셸의 렌더 lane 처리기다(Docs/Design/RocksStrata 37장 STD190·37.10절 1). 엔진 렌더 자원
// 하나(EngineRenderResources)를 UI 렌더러(UiLaneRenderer)·장면 lane
// 렌더러(SceneLaneRenderer)·텍스처 미리보기 렌더러(TexturePreviewLaneRenderer —
// Docs/Design/TextureEditor.ko.md 7.2절)가 함께 쓴다 — 한 lane·한 handle 테이블이라 view 출력
// 대상(UI 렌더 타깃)을 장면과 UI가 같이 쓴다. StandaloneShaderHost가 Freeze한 뒤에 lane을 시작한다.
// 장면 렌더러를 열지 못하면 lane 시작이 실패한다(장면 없이 UI만으로 열지 않는다).
//
// 사용 예(셸 RunShell):
//   auto* shaders = modules.Services().Find<render::EngineShaderHost>();
//   EditorLaneProcessor processor(allocator, shaders->SharedConstantSlots(),
//                                 render::RendererStartupSettingsFromCVars());
//   config.processor = &processor;
//   config.pump = EditorLaneProcessor::Pump();
//   lane.Start(config);
//   ui::LaneUiRenderer renderer(allocator, lane, processor.Ui());
//   render::LaneSceneRenderer scenes(lane, processor.Scenes());
//
// 수명: slots는 이 객체보다 오래 산다(프로세스 엔진 셰이더 호스트). lane Shutdown이 OnLaneStop을
// 부른 뒤 부순다.
class EditorLaneProcessor final : public render::RenderLaneProcessor {
public:
    // startup은 렌더러를 만들 때 한 번 정하는 설정이다(Renderer 53.1절 FU1 — 셸이 설정이 묶인
    // 스레드에서 읽어 준다).
    EditorLaneProcessor(Allocator& allocator, const render::SharedConstantSlotTable& slots,
                        const render::RendererStartupSettings& startup) noexcept;

    EditorLaneProcessor(const EditorLaneProcessor&) = delete;
    EditorLaneProcessor& operator=(const EditorLaneProcessor&) = delete;

    // 엔진 셰이더 집합 → UI 렌더러 → 장면 렌더러 → 텍스처 미리보기 순서로 연다. 실패는 원인을
    // Error로 남기고 그 오류다(연 것은 lane이 OnLaneStop으로 되돌린다).
    Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override;
    // 텍스처 미리보기 → 장면 → UI → 자원 Retire 순서다(37장 STD201).
    void OnLaneStop(render::RenderLaneContext& context) noexcept override;

    render::EngineRenderResources* EngineResources() noexcept override {
        return &resources_;
    }

    ui::UiLaneRenderer& Ui() noexcept {
        return ui_;
    }

    render::SceneLaneRenderer& Scenes() noexcept {
        return scenes_;
    }

    TexturePreviewLaneRenderer& TexturePreview() noexcept {
        return texturePreview_;
    }

    // lane 대기 중 펌프다(UI 전용 처리기와 같다 — 보낸 메시지만 처리한다, UI 툴킷 18.5절).
    static render::RenderLanePump Pump() noexcept;

private:
    const render::SharedConstantSlotTable& slots_;
    render::EngineRenderResources resources_;
    ui::UiLaneRenderer ui_;
    // 장면 가시성 ParallelFor scheduler다(장면 렌더러보다 먼저 만들고 나중에 부순다).
    WorkerScheduler scheduler_;
    render::SceneLaneRenderer scenes_;
    TexturePreviewLaneRenderer texturePreview_;
};

} // namespace rocks::editor
