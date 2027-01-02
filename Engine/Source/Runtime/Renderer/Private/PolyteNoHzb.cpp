#include "PolyteNoHzb.h"

#include <Graphics/DeviceTypes.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>

namespace rocks::render {

namespace {

TraceScopeName PolyteNoHzbPassName("Renderer.PolyteNoHzb");

} // namespace

Result<GraphTextureView> MakePolyteNoHzb(RenderGraph& graph) noexcept {
    using Out = Result<GraphTextureView>;
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto texture = graph.CreateTexture(desc, "PolyteNoHzb");
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.RenderTarget(texture.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
    auto cleared = graph.AddPass(PolyteNoHzbPassName, GraphPassKind::Raster, GraphPassFlags::None,
                                 accesses, [](GraphPassContext&) noexcept {});
    return cleared ? graph.CreateTextureView(texture.Value(), graphics::TextureViewDesc{})
                   : Out::Failure(cleared.Error());
}

} // namespace rocks::render
