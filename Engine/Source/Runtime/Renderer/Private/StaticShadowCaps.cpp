#include <Renderer/LayeredSurfaceTargets.h>
#include <Renderer/StaticShadowCaps.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

StaticShadowCaps ResolveStaticShadowCaps(DeferredStorage storage,
                                         const StaticShadowSupport& support) noexcept {
    StaticShadowCaps caps;
    caps.forward = support.staticLighting;
    caps.deferred = support.staticLighting && storage != DeferredStorage::None &&
                    support.formatColorTargets >= GBufferPassTargetsWithStaticShadow &&
                    support.deviceColorTargets >= GBufferPassTargetsWithStaticShadow &&
                    support.independentBlend;
    return caps;
}

} // namespace rocks::render
