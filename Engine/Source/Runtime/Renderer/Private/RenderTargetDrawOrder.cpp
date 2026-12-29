#include <Renderer/RenderTargetDrawOrder.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

// 막힌 번호를 더 기다리지 않아도 되는가다. oldestLive가 더 크면 그 요청은 취소됐다.
bool IsReleased(uint64 blocked, const RenderTargetDrawList& packet) noexcept {
    if (packet.oldestLive > blocked) {
        return true;
    }

    for (const RenderTargetDrawRequest& request : packet.requests) {
        if (request.number == blocked) {
            return true;
        }
    }

    return false;
}

} // namespace

RenderTargetDrawOrder::RenderTargetDrawOrder(Allocator& allocator) noexcept : entries_(allocator) {
}

uint64 RenderTargetDrawOrder::Blocked(RenderSceneId scene,
                                      const RenderTargetDrawList& packet) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.scene == scene) {
            return IsReleased(entry.number, packet) ? NotBlocked : entry.number;
        }
    }

    return NotBlocked;
}

void RenderTargetDrawOrder::Finish(RenderSceneId scene, const RenderTargetDrawList& packet,
                                   uint64 firstNotReady) noexcept {
    const uint64 kept = Blocked(scene, packet);
    const uint64 number = firstNotReady < kept ? firstNotReady : kept;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].scene != scene) {
            continue;
        }

        if (number == NotBlocked) {
            (void)entries_.TryRemoveAtSwap(index);
        } else {
            entries_[index].number = number;
        }

        return;
    }

    if (number != NotBlocked && !entries_.TryPushBack(Entry{scene, number})) {
        Log::Error(LogRenderer,
                   "Out of memory while holding back render target draws after {Number}; draws "
                   "that were already sent may run before it",
                   number);
    }
}

void RenderTargetDrawOrder::Remove(RenderSceneId scene) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].scene == scene) {
            (void)entries_.TryRemoveAtSwap(index);
            return;
        }
    }
}

} // namespace rocks::render
