#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/ShaderResourceMap.h>
#include <Renderer/RendererLog.h>

namespace rocks::render::post_pass {

Result<PostShaderPass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                const shader::ShaderTypeName& type, uint32 permutation,
                                const shader::ShaderParameterLayout& layout,
                                const graphics::PipelineBindingNames& names,
                                uint32 vertexEntry) noexcept {
    using ResultType = Result<PostShaderPass>;
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
    if (!entry) {
        return ResultType::Failure(entry.Error());
    }

    const bool drawn = vertexEntry != NoShaderSetEntry;
    const shader::ShaderBindingLayout* stages[] = {
        shaders.BindingLayout(drawn ? vertexEntry : entry.Value()),
        drawn ? shaders.BindingLayout(entry.Value()) : nullptr};
    const char* reason = nullptr;
    auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
    if (!built) {
        Log::Error(LogRenderer, "Renderer post process {Type} resource map failed: {Reason}",
                   type.name, reason != nullptr ? reason : "no reason");
        return ResultType::Failure(built.Error());
    }

    auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
    if (!owned) {
        return ResultType::Failure(owned.Error());
    }

    PostShaderPass pass;
    pass.entry = entry.Value();
    pass.map = Move(owned.Value());
    return ResultType::Success(Move(pass));
}

Result<GraphTextureView> CreateMipView(RenderGraph& graph, GraphTexture texture, uint32 mip,
                                       graphics::ViewAccess access) noexcept {
    graphics::TextureViewDesc desc;
    desc.firstMip = mip;
    desc.mipCount = 1;
    desc.access = access;
    return graph.CreateTextureView(texture, desc);
}

Result<GraphTexture> CreateTexture(RenderGraph& graph, IntVec2 size, uint32 mips,
                                   graphics::PixelFormat format, const char* name,
                                   bool drawn) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.mipLevels = mips;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    if (drawn) {
        desc.usage = desc.usage | graphics::TextureUsage::RenderTarget;
    }

    return graph.CreateTexture(desc, name);
}

Result<PassTarget> CreateTarget(RenderGraph& graph, bool wanted, IntVec2 size,
                                graphics::PixelFormat format, const char* name,
                                bool drawn) noexcept {
    using ResultType = Result<PassTarget>;
    PassTarget target;
    if (!wanted) {
        return ResultType::Success(target);
    }

    auto texture = CreateTexture(graph, size, 1, format, name, drawn);
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    auto view = CreateMipView(graph, texture.Value(), 0, graphics::ViewAccess::ReadWrite);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    target.texture = texture.Value();
    target.write = view.Value();
    return ResultType::Success(target);
}

SamplerOverride BilinearSampler(graphics::AddressMode address) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Bilinear;
    desc.addressU = address;
    desc.addressV = address;
    desc.addressW = address;
    return SamplerOverride::Of(desc);
}

ComputeGroupCount GroupsOf(IntVec2 size) noexcept {
    return GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y), GroupSide,
                         GroupSide);
}

Result<GraphBuffer> CreateQuadIndexBuffer(RenderGraph& graph, const char* name) noexcept {
    using ResultType = Result<GraphBuffer>;
    constexpr uint32 QuadVertexCount = 4;
    constexpr uint16 Corners[QuadIndexCount] = {0, 1, 2, 2, 1, 3};
    uint16 indices[InstanceIndexCount] = {};
    for (uint32 index = 0; index < InstanceIndexCount; ++index) {
        const uint32 quad = index / QuadIndexCount;
        indices[index] =
            static_cast<uint16>(quad * QuadVertexCount + Corners[index % QuadIndexCount]);
    }

    graphics::BufferDesc desc;
    desc.size = sizeof(indices);
    desc.usage = graphics::BufferUsage::Index;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return buffer;
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(indices), sizeof(indices)));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    return buffer;
}

} // namespace rocks::render::post_pass
