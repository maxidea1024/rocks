#pragma once

#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/RenderLane.h>
#include <UiRender/UiLaneRenderer.h>

namespace rocks::ui {

// 엔진 렌더러 없이 UI만 그리는 프로그램의 렌더 lane 처리기다(Docs/Design/UiToolkit 18.5절·33.7절).
// lane 시작 때 엔진 셰이더 집합(StandaloneShaderHost::OpenShaders)과 UI 렌더러(UiLaneRenderer)를
// 열고, 정지 때 닫는다. 창 표면·텍스처·프레임은 LaneUiRenderer가 lane 작업으로 보낸다.
// StandaloneShaderHost가 Ready인 뒤에 lane을 시작한다.
//
// 사용 예:
//   StandaloneUiLaneProcessor processor(allocator);
//   render::RenderLaneConfig config;
//   config.processor = &processor;
//   config.pump = StandaloneUiLaneProcessor::Pump();
//   lane.Start(config);
//   LaneUiRenderer renderer(allocator, lane, processor.Ui());
class ROCKS_UIWINDOWHOST_API StandaloneUiLaneProcessor final : public render::RenderLaneProcessor {
public:
    explicit StandaloneUiLaneProcessor(Allocator& allocator) noexcept;

    Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override;
    void OnLaneStop(render::RenderLaneContext& context) noexcept override;

    render::EngineRenderResources* EngineResources() noexcept override {
        return &resources_;
    }

    UiLaneRenderer& Ui() noexcept {
        return ui_;
    }

    // lane 대기 중 펌프다. 보낸 메시지만 처리한다(입력 같은 게시 메시지는 큐에 남아 다음 정상
    // 펌프가 처리한다 — 재진입 없음, 스왑 체인이 창 스레드로 보내는 메시지 교착 방지, 18.5절).
    static render::RenderLanePump Pump() noexcept;

private:
    render::EngineRenderResources resources_;
    UiLaneRenderer ui_;
};

} // namespace rocks::ui
