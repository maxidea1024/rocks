#include "RendererVirtualShadowDraws.h"

#include <Core/Memory/FrameArena.h>
#include <Renderer/VirtualShadowMeshDraws.h>

namespace rocks::render {

usize SamePassCount(Span<const InstanceBatch> batches, usize first) noexcept {
    usize end = first + 1;
    while (end < batches.Size() && batches[end].pass == batches[first].pass) {
        ++end;
    }

    return end - first;
}

void MakeVirtualShadowTemplates(Span<const DrawBatch> draws, Span<const InstanceBatch> batches,
                                Span<VirtualShadowMeshTemplate> out) noexcept {
    for (VirtualShadowMeshTemplate& entry : out) {
        entry = VirtualShadowMeshTemplate{};
    }

    for (const DrawBatch& draw : draws) {
        // 묶음은 섹션 하나다.
        out[draw.source] =
            VirtualShadowMeshTemplate{draw.sections[0].indexCount, draw.sections[0].firstIndex,
                                      VirtualShadowItemInstances(batches[draw.source])};
    }
}

Result<Span<const DrawBatch>> ExpandVirtualShadowDraws(FrameArena& arena,
                                                       Span<const DrawBatch> draws,
                                                       const VirtualShadowMeshList& list) noexcept {
    using Out = Result<Span<const DrawBatch>>;
    auto expanded = arena.TryNewArray<DrawBatch>(draws.Size() * VirtualShadowWindowSizeCount);
    if (!expanded) {
        return Out::Failure(expanded.Error());
    }

    usize count = 0;
    for (uint32 size = 0; size < VirtualShadowWindowSizeCount; ++size) {
        const uint32 texels = VirtualShadowWindowTexels(size);
        auto viewport = arena.TryNew<graphics::Viewport>(graphics::Viewport{
            0.0f, 0.0f, static_cast<float>(texels), static_cast<float>(texels), 0.0f, 1.0f});
        auto scissor =
            arena.TryNew<graphics::ScissorRect>(graphics::ScissorRect{0, 0, texels, texels});
        if (!viewport || !scissor) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        for (const DrawBatch& draw : draws) {
            DrawBatch& out = expanded.Value()[count++];
            out = draw;
            out.viewport = viewport.Value();
            out.scissor = scissor.Value();
            out.virtualShadowSlot = draw.source * VirtualShadowWindowSizeCount + size;
            out.indirect = true;
            out.indirectArgs = list.arguments;
            out.indirectOffset = VirtualShadowMeshArgumentOffset(out.virtualShadowSlot);
            out.firstArg = 0;
        }
    }

    return Out::Success(Span<const DrawBatch>(expanded.Value().Data(), count));
}

} // namespace rocks::render
