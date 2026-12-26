#include <Renderer/RadiaGatherHistory.h>

#include <Renderer/Renderer.h>

#include "OwnedBuffer.h"

namespace rocks::render {

namespace {

constexpr usize RadiaViewHistoryTextures = 10;
constexpr usize RadiaClosureHistoryTextures = 3;
constexpr usize RadiaGatherHistoryTextures =
    RadiaViewHistoryTextures + RadiaClosureHistoryTextures * RadiaClosureHistoryCount;
constexpr char RadiaGatherHistoryLabel[] = "Radia gather history";

bool IsReadyTexture(const RenderHandleTable& handles, RenderHandle texture) noexcept {
    const auto state = handles.State(texture);
    return state && state.Value() == RenderResourceState::Ready;
}

// 만들지 않은 것은 null이다.
bool IsReadyOrNull(const RenderHandleTable& handles, RenderHandle texture) noexcept {
    return texture.IsNull() || IsReadyTexture(handles, texture);
}

bool IsReadyHistory(const RenderHandleTable& handles, const RadiaGatherHistory& history) noexcept {
    // 앞의 넷은 늘 있고, 반사와 반투명 볼륨, 둘째부터의 closure는 만든 view만 있다.
    const RenderHandle required[] = {history.probePosition, history.probeRadiance, history.gather,
                                     history.sceneDepth};
    for (const RenderHandle texture : required) {
        if (!IsReadyTexture(handles, texture)) {
            return false;
        }
    }

    const RenderHandle optional[] = {history.reflection,           history.reflectionFrames,
                                     history.frontLayerReflection, history.frontLayerFrames,
                                     history.frontLayerDepth,      history.translucency};
    for (const RenderHandle texture : optional) {
        if (!IsReadyOrNull(handles, texture)) {
            return false;
        }
    }

    for (const RadiaClosureHistory& closure : history.closures) {
        if (!IsReadyOrNull(handles, closure.gather) ||
            !IsReadyOrNull(handles, closure.reflection) ||
            !IsReadyOrNull(handles, closure.reflectionFrames)) {
            return false;
        }
    }

    return true;
}

bool ContinuesView(Span<const RenderViewResult> views, ViewId view) noexcept {
    for (const RenderViewResult& result : views) {
        if (result.view.id == view) {
            return !result.historyReset;
        }
    }

    return false;
}

void HandBackHistory(RadiaGatherHistory& history, Array<RenderHandle>& retired) noexcept {
    RenderHandle* textures[RadiaViewHistoryTextures] = {
        &history.probePosition,        &history.probeRadiance,    &history.gather,
        &history.sceneDepth,           &history.reflection,       &history.reflectionFrames,
        &history.frontLayerReflection, &history.frontLayerFrames, &history.frontLayerDepth,
        &history.translucency};
    for (RenderHandle* texture : textures) {
        HandBackResource(*texture, retired, RadiaGatherHistoryLabel);
    }

    for (RadiaClosureHistory& closure : history.closures) {
        RenderHandle* handles[RadiaClosureHistoryTextures] = {&closure.gather, &closure.reflection,
                                                              &closure.reflectionFrames};
        for (RenderHandle* texture : handles) {
            HandBackResource(*texture, retired, RadiaGatherHistoryLabel);
        }
    }
}

const RadiaGatherHistory* FindHistory(const Array<RadiaGatherHistory>& list, ViewId view) noexcept {
    for (const RadiaGatherHistory& history : list) {
        if (history.view == view) {
            return &history;
        }
    }

    return nullptr;
}

} // namespace

Result<void> RadiaGatherHistoryList::BeginFrame(const RenderHandleTable& handles,
                                                Span<const RenderViewResult> views,
                                                Array<RenderHandle>& retired) noexcept {
    // 자리를 먼저 확보한다. 넘기다 실패하면 이미 놓은 handle을 다시 놓게 된다.
    if (auto reserved =
            retired.TryReserve(retired.Size() + latest_.Size() * RadiaGatherHistoryTextures);
        !reserved) {
        return reserved;
    }

    if (auto reserved = previous_.TryReserve(latest_.Size()); !reserved) {
        return reserved;
    }

    previous_.Clear();
    for (RadiaGatherHistory& history : latest_) {
        if (ContinuesView(views, history.view) && IsReadyHistory(handles, history)) {
            (void)previous_.TryPushBack(history);
        }

        HandBackHistory(history, retired);
    }

    latest_.Clear();
    return Result<void>::Success();
}

const RadiaGatherHistory* RadiaGatherHistoryList::Previous(ViewId view) const noexcept {
    return FindHistory(previous_, view);
}

const RadiaGatherHistory* RadiaGatherHistoryList::Latest(ViewId view) const noexcept {
    return FindHistory(latest_, view);
}

Result<void> RadiaGatherHistoryList::Record(const RadiaGatherHistory& history) noexcept {
    return latest_.TryPushBack(history);
}

void RadiaGatherHistoryList::Release(Array<RenderHandle>& retired) noexcept {
    for (RadiaGatherHistory& history : latest_) {
        HandBackHistory(history, retired);
    }

    latest_.Clear();
    previous_.Clear();
}

} // namespace rocks::render
