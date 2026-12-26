#pragma once

#include <Core/Containers/Span.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/Renderer.h>

// view마다 다음 프레임에 넘기는 텍스처들이 함께 쓰는 판정이다(RadiaGatherHistory,
// RayShadowHistory).
namespace rocks::render {

inline bool IsReadyTexture(const RenderHandleTable& handles, RenderHandle texture) noexcept {
    const auto state = handles.State(texture);
    return state && state.Value() == RenderResourceState::Ready;
}

// 이번 프레임에도 있고 이력이 끊기지 않은 view인가다.
inline bool ContinuesView(Span<const RenderViewResult> views, ViewId view) noexcept {
    for (const RenderViewResult& result : views) {
        if (result.view.id == view) {
            return !result.historyReset;
        }
    }

    return false;
}

} // namespace rocks::render
