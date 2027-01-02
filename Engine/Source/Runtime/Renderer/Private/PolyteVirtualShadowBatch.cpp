#include <Renderer/PolyteVirtualShadowBatch.h>

#include <Renderer/PolyteVirtualShadowView.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

Result<void> PolyteVirtualShadowBatch::Build(const VirtualShadowMapList& maps,
                                             Span<const PolyteVirtualShadowLight> lights,
                                             usize& next) noexcept {
    views_.Clear();
    runs_.Clear();
    for (; next < lights.Size(); ++next) {
        const PolyteVirtualShadowLight& light = lights[next];
        if (light.chunks.IsEmpty()) {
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

        for (const VirtualShadowPolyteChunk& chunk : light.chunks) {
            if (auto added = runs_.AddSlots(chunk.firstGpuRow, chunk.slots,
                                            PolyteMapRun::Payload(first, chunk.flags), chunk.maps);
                !added) {
                return added;
            }
        }
    }

    return runs_.Finish();
}

} // namespace rocks::render
