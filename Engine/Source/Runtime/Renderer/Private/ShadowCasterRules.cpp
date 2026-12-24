#include <RenderData/SceneChangeList.h>
#include <Renderer/ShadowCasterRules.h>

namespace rocks::render {

bool CanCastShadow(uint32 flags, ShadowCasterSet casters, UnbuiltCasterRule unbuilt) noexcept {
    const bool isBaked = (flags & RenderInstanceBakedOccluder) != 0;
    const bool isStatic = (flags & RenderInstanceCastsStaticShadow) != 0;
    if ((unbuilt == UnbuiltCasterRule::SkipStatic && isStatic) ||
        (unbuilt == UnbuiltCasterRule::SkipUnbaked && isStatic && !isBaked)) {
        return false;
    }

    return casters == ShadowCasterSet::All || (casters == ShadowCasterSet::Baked) == isBaked;
}

} // namespace rocks::render
