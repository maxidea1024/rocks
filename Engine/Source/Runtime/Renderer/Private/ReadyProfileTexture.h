#pragma once

#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderProfileTexture.h>

namespace rocks::render {

// profile의 텍스처 가운데 이번 프레임에 읽을 수 있는 것이다(아직 준비되지 않았으면 null).
inline RenderTextureRef ReadyProfileTexture(const RenderHandleTable& handles,
                                            const RenderProfileTexture& source) noexcept {
    if (source.texture.IsNull()) {
        return RenderTextureRef{};
    }

    auto state = handles.State(RenderHandle{source.texture.slot});
    return state && state.Value() == RenderResourceState::Ready ? source.texture
                                                                : RenderTextureRef{};
}

} // namespace rocks::render
