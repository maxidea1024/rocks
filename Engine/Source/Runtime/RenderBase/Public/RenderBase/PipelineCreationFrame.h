#pragma once

#include <Base/Types.h>
#include <Platform/Clock.h>
#include <RenderBase/PipelineCreationLog.h>

namespace rocks::render {

// 렌더 lane이 프레임을 그리는 동안을 재서 기록에 알린다(Docs/Design/PipelinePrewarm 4.3절).
// 프레임을 그리는 함수의 맨 앞에 둔다. 기록이 null이면 아무 일도 하지 않는다.
//
// 사용 예:
//   void MyLaneRenderer::Render(RenderFrameContext& context, const Packet& packet) noexcept {
//       render::PipelineCreationFrame frame(&resources_->PipelineLog(), context.FrameNumber());
//       ...
//   }
class PipelineCreationFrame final {
public:
    PipelineCreationFrame(PipelineCreationLog* log, uint64 frame) noexcept : log_(log) {
        if (log_ != nullptr) {
            log_->BeginFrame(frame);
            started_ = platform::MonotonicNanoseconds();
        }
    }

    ~PipelineCreationFrame() noexcept {
        if (log_ != nullptr) {
            log_->EndFrame(platform::MonotonicNanoseconds() - started_);
        }
    }

    PipelineCreationFrame(const PipelineCreationFrame&) = delete;
    PipelineCreationFrame& operator=(const PipelineCreationFrame&) = delete;

private:
    PipelineCreationLog* log_ = nullptr;
    uint64 started_ = 0;
};

} // namespace rocks::render
