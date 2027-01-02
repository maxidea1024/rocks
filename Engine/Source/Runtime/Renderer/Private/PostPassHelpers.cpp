#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererLog.h>

namespace rocks::render::post_pass {

namespace {

TraceScopeName EmptyPassName("Renderer.PostEmpty");

} // namespace

Result<PostShaderPass> OpenPass(Allocator& allocator, ShaderSet& shaders,
                                const shader::ShaderTypeName& type, uint32 permutation,
                                const shader::ShaderParameterLayout& layout) noexcept {
    return OpenPass(allocator, shaders, type, permutation, layout, {}, NoShaderSetEntry);
}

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
    auto built = drawn ? ShaderResourceMap::Build(allocator, layout, stages, names, &reason)
                       : ShaderResourceMap::BuildCompute(allocator, layout, stages[0], &reason);
    if (!built) {
        Log::Error(LogRenderer, "Renderer pass {Type} resource map failed: {Reason}", type.name,
                   reason != nullptr ? reason : "no reason");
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

// 쓰기 상태로 열기만 하는 pass가 있어야 그래프의 "쓰기 전 읽기" 검사를 지난다.
Result<GraphTexture> AddEmptyTexture(RenderGraph& graph, uint32 width, graphics::PixelFormat format,
                                     const char* name,
                                     graphics::TextureDimension dimension) noexcept {
    graphics::TextureDesc desc;
    desc.dimension = dimension;
    desc.width = width;
    desc.height = 1;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return texture;
    }

    auto write = CreateMipView(graph, texture.Value(), 0, graphics::ViewAccess::ReadWrite);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(EmptyPassName, GraphPassKind::Compute, GraphPassFlags::None,
                               accesses, [](GraphPassContext&) noexcept {});
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return texture;
}

GraphicsPipelineRequest WithColorFormat(const GraphicsPipelineRequest& request,
                                        graphics::PixelFormat format) noexcept {
    GraphicsPipelineRequest changed = request;
    changed.state.colorFormats[0] = format;
    return changed;
}

graphics::Viewport RectViewport(IntVec2 min, IntVec2 size) noexcept {
    return graphics::Viewport{static_cast<float>(min.x),
                              static_cast<float>(min.y),
                              static_cast<float>(size.x),
                              static_cast<float>(size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect RectScissor(IntVec2 min, IntVec2 size) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(min.x), static_cast<uint32>(min.y),
                                 static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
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
