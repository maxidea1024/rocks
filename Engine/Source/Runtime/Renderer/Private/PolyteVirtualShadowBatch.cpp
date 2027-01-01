#include <Renderer/PolyteVirtualShadowBatch.h>

#include <Renderer/PolyteVirtualShadowView.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

Result<void> PolyteVirtualShadowBatch::Build(const VirtualShadowMapList& maps,
                                             Span<const PolyteVirtualShadowLight> lights,
                                             usize& next) noexcept {
    views_.Clear();
    candidates_.Clear();
    for (; next < lights.Size(); ++next) {
        const PolyteVirtualShadowLight& light = lights[next];
        if (light.casters.IsEmpty()) {
            continue;
        }

        const uint32 first = static_cast<uint32>(views_.Size());
        if (first + PolyteVirtualShadowViewCount(maps, light.light) >
            polyte_layout::PolyteMaxCullViews) {
            break;
        }

        if (auto appended =
                AppendPolyteVirtualShadowViews(maps, light.light, light.cameras, views_);
            !appended) {
            return appended;
        }

        if (auto reserved =
                candidates_.TryEnsureCapacity(candidates_.Size() + light.casters.Size());
            !reserved) {
            return reserved;
        }

        for (const VirtualShadowCaster& caster : light.casters) {
            (void)candidates_.TryPushBack(PolyteMapCandidate{caster.row, first, caster.maps});
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
