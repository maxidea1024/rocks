#include <RenderData/SceneChangeList.h>
#include <Renderer/BasePassDrawState.h>

namespace rocks::render {

BasePassDrawState BasePassDrawStateOf(uint32 instanceFlags) noexcept {
    const bool castShadow = (instanceFlags & RenderInstanceCastShadow) != 0;
    BasePassDrawState state;
    state.receivesDecals = (instanceFlags & RenderInstanceNoDecals) == 0;
    state.castContactShadow = castShadow && (instanceFlags & RenderInstanceNoContactShadow) == 0;
    state.alphaHoldout = (instanceFlags & RenderInstanceAlphaHoldout) != 0;
    state.selfShadowOnly = castShadow && (instanceFlags & RenderInstanceSelfShadowOnly) != 0;
    return state;
}

} // namespace rocks::render
