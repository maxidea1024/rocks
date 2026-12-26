#pragma once

#include <RenderData/RenderTargetDraw.h>

namespace rocks::render {

// 같은 대상에 이어지는 render target 그리기를 묶어 mip을 한 번만 만들게 한다
// (Docs/Design/RenderTargetTexture 7.4절). 다른 대상에 그리는 다음 요청은 새 mip을 읽을 수 있어, 그
// 앞에서 만든다.
//
// 사용 예:
//   for (const RenderTargetDrawRequest& request : requests) {
//       if (const RenderTargetDrawRequest* ended = run.EndBefore(request)) { MakeMips(*ended); }
//       if (Draw(request)) { run.NoteDrawn(request); }
//   }
//   if (const RenderTargetDrawRequest* ended = run.End()) { MakeMips(*ended); }
//
// 요청을 빌린다. 요청은 묶음이 끝날 때까지 산다.
class RenderTargetMipRun {
public:
    // next가 다른 대상에 그리면 지금 묶음을 끝내고, 그 묶음에서 마지막으로 그린 요청을 돌려준다.
    // 만들 mip이 없으면 null이다.
    const RenderTargetDrawRequest* EndBefore(const RenderTargetDrawRequest& next) noexcept {
        return last_ != nullptr && last_->target.texture != next.target.texture ? End() : nullptr;
    }

    // 요청 하나를 그렸다. 자동 mip이 아닌 대상과 지우기는 세지 않는다.
    void NoteDrawn(const RenderTargetDrawRequest& request) noexcept {
        if (request.generatesMips) {
            last_ = &request;
        }
    }

    const RenderTargetDrawRequest* End() noexcept {
        const RenderTargetDrawRequest* ended = last_;
        last_ = nullptr;
        return ended;
    }

private:
    const RenderTargetDrawRequest* last_ = nullptr;
};

} // namespace rocks::render
