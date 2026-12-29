#include <WorldIntegration/Rendering/VirtualTextureReferences.h>

namespace rocks {

VirtualTextureIds CollectVirtualTextures(Span<const SoftObjectRef<Object>> references) noexcept {
    VirtualTextureIds out;
    for (const SoftObjectRef<Object>& reference : references) {
        const render::RenderVirtualTextureId id{reference.asset};
        bool skipped = out.count == render::RenderMaxVirtualTexturesPerInstance ||
                       !IsVirtualTextureReference(reference);
        for (const render::RenderVirtualTextureId& listed : out.View()) {
            skipped = skipped || listed == id;
        }

        if (!skipped) {
            out.ids[out.count++] = id;
        }
    }

    return out;
}

} // namespace rocks
