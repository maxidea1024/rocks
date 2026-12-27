#include <Renderer/RayShadowHistory.h>

#include "OwnedBuffer.h"
#include "ViewHistory.h"

namespace rocks::render {

namespace {

constexpr usize RayShadowHistoryTextures = 2;
constexpr char RayShadowHistoryLabel[] = "Ray shadow history";

void HandBackRayShadowHistory(RayShadowHistory& history, Array<RenderHandle>& retired) noexcept {
    HandBackResource(history.surface, retired, RayShadowHistoryLabel);
    HandBackResource(history.signal, retired, RayShadowHistoryLabel);
}

const RayShadowHistory* FindRayShadowHistory(const Array<RayShadowHistory>& list,
                                             ViewId view) noexcept {
    for (const RayShadowHistory& history : list) {
        if (history.view == view) {
            return &history;
        }
    }

    return nullptr;
}

} // namespace

uint32 RayShadowHistory::LayerOf(const RayShadowLight& light) const noexcept {
    for (uint32 layer = 0; layer < lightCount; ++layer) {
        if (lights[layer].id == light.id && lights[layer].kind == light.kind) {
            return layer;
        }
    }

    return NoRayShadowHistoryLayer;
}

Result<void> RayShadowHistoryList::BeginFrame(const RenderHandleTable& handles,
                                              Span<const RenderViewResult> views,
                                              Array<RenderHandle>& retired) noexcept {
    // 자리를 먼저 확보한다. 넘기다 실패하면 이미 놓은 handle을 다시 놓게 된다.
    if (auto reserved =
            retired.TryReserve(retired.Size() + latest_.Size() * RayShadowHistoryTextures);
        !reserved) {
        return reserved;
    }

    if (auto reserved = previous_.TryReserve(latest_.Size()); !reserved) {
        return reserved;
    }

    previous_.Clear();
    for (RayShadowHistory& history : latest_) {
        if (ContinuesView(views, history.view) && IsReadyResource(handles, history.surface) &&
            IsReadyResource(handles, history.signal)) {
            (void)previous_.TryPushBack(history);
        }

        HandBackRayShadowHistory(history, retired);
    }

    latest_.Clear();
    return Result<void>::Success();
}

const RayShadowHistory* RayShadowHistoryList::Previous(ViewId view) const noexcept {
    return FindRayShadowHistory(previous_, view);
}

const RayShadowHistory* RayShadowHistoryList::Latest(ViewId view) const noexcept {
    return FindRayShadowHistory(latest_, view);
}

Result<void> RayShadowHistoryList::Record(const RayShadowHistory& history) noexcept {
    return latest_.TryPushBack(history);
}

void RayShadowHistoryList::Release(Array<RenderHandle>& retired) noexcept {
    for (RayShadowHistory& history : latest_) {
        HandBackRayShadowHistory(history, retired);
    }

    latest_.Clear();
    previous_.Clear();
}

} // namespace rocks::render
