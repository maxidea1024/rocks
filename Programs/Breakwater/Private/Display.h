#pragma once

#include "Scene.h"

#include "Capture.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <Renderer/RendererLaneScenes.h>
#include <Task/WorkerScheduler.h>
#include <UiRender/UiLaneRenderer.h>

namespace breakwater {

// 게임 스레드에서 기록한 창과 장면이다. 배열은 제출한 렌더 프레임의 arena가 소유한다.
struct Frame {
    rocks::ui::UiWindowSurfaceId surface;
    rocks::uint32 width;
    rocks::uint32 height;
    rocks::Span<const rocks::render::RendererFramePacket> scenes;
    rocks::Span<const rocks::render::RenderSceneId> removed;
    bool capture = false;
    bool snapshot = false;
};

struct CloseDisplay {
    rocks::uint32 reserved = 0;
};

// 장치와 셰이더 호스트를 빌린다. 렌더 lane이 멈출 때까지 두 자원을 유지해야 한다.
// 창 표면은 UI 렌더러가 소유하며, 화면 합성은 엔진의 후처리 사슬에서 직접 끝난다.
class Display final : public rocks::render::RenderLaneProcessor {
public:
    Display(rocks::Allocator& allocator, const rocks::render::EngineShaderHost& host,
            Scene scene) noexcept;

    // 게임 스레드에서는 LaneUiRenderer를 생성할 때만 주소를 전달한다.
    rocks::ui::UiLaneRenderer& SurfaceOwner() noexcept {
        return ui_;
    }

    rocks::Result<void> OnLaneStart(rocks::render::RenderLaneContext& context) noexcept override;
    void OnLaneStop(rocks::render::RenderLaneContext& context) noexcept override;

    static void Draw(rocks::render::RenderFrameContext& context, Frame& frame) noexcept;

    // 프레임이 모두 끝난 뒤 자원 큐를 닫기 전에 실행한다. 여러 번 호출해도 안전하다.
    static void Close(rocks::render::RenderLaneContext& context, CloseDisplay&) noexcept;

private:
    void Retire(rocks::render::RenderLaneContext& context) noexcept;

    Capture capture_;
    rocks::Allocator& allocator_;
    const rocks::render::EngineShaderHost& host_;
    rocks::render::EngineRenderResources resources_;
    rocks::ui::UiLaneRenderer ui_;
    rocks::UniquePtr<rocks::render::PipelineCache> cache_;
    rocks::UniquePtr<rocks::render::GraphResourcePool> pool_;
    rocks::WorkerScheduler scheduler_;
    rocks::render::RendererLaneScenes scenes_;
    rocks::Array<rocks::render::RenderHandle> retired_;
    rocks::Array<rocks::render::RendererSceneOutput> outputs_;
};

} // namespace breakwater

ROCKS_LANE_TRANSFERABLE(breakwater::Frame);
ROCKS_LANE_TRANSFERABLE(breakwater::CloseDisplay);
