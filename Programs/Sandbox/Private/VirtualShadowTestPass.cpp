#include "VirtualShadowTestPass.h"

#if SANDBOX_POLYTE_BUILD
#include "SandboxShaders.h"

#include <Core/Move.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowMeshLayout.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace virtual_shadow_test_pass {

using namespace render::virtual_shadow_layout;

constexpr uint32 WindowPages[VirtualShadowMeshWindowSizes] = {
    VirtualShadowSmallWindowPages, VirtualShadowMiddleWindowPages, VirtualShadowLargeWindowPages};

bool IsPoolResource(const shader::ShaderBindingResource& resource) noexcept {
    return resource.structId ==
           shader::ShaderParameterLayoutOf<render::VirtualShadowDrawParameters>().structId;
}

// 지형의 heightmap은 그리기마다 달라 자원 지도 밖에서 묶는다.
bool IsOutsideMeshMap(const shader::ShaderBindingResource& resource) noexcept {
    const StringView name = resource.name;
    return IsPoolResource(resource) || name == "TerrainHeightmap" ||
           name == "TerrainHeightmapSampler";
}

bool IsOutsidePoolMap(const shader::ShaderBindingResource& resource) noexcept {
    return !IsPoolResource(resource);
}

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "sceneResources_instanceData";
    names.bufferViews[1] = "sceneResources_instanceIndices";
    names.bufferViews[2] = render::VirtualShadowMapsName;
    names.bufferViews[3] = render::VirtualShadowTableName;
    names.bufferViews[4] = "sceneResources_terrainData";
    names.writableTextures[0] = render::VirtualShadowDepthsName;
    return names;
}

} // namespace virtual_shadow_test_pass

bool VirtualShadowTestPass::Open(render::ShaderSet& shaders, uint64 vertexInput) noexcept {
    using namespace virtual_shadow_test_pass;
    auto vertex = shaders.FindEntry(render::VirtualShadowDepthVertexType.hash, vertexInput);
    auto pixel = shaders.FindEntry(render::VirtualShadowDepthPixelType.hash, vertexInput);
    if (!test_.Check(vertex && pixel, "the pool depth shaders are in the engine set")) {
        return false;
    }

    shaders_ = &shaders;
    vertexEntry_ = vertex.Value();
    pixelEntry_ = pixel.Value();
    vertexLayout_ = shaders.BindingLayout(vertexEntry_);
    const shader::ShaderBindingLayout* const stages[] = {vertexLayout_,
                                                         shaders.BindingLayout(pixelEntry_)};
    const char* reason = nullptr;
    auto slotMap = render::SharedConstantSlotMap::Build(shaders::Host().SharedConstantSlots(),
                                                        stages, &reason);
    auto mesh = render::ShaderResourceMap::Build(
        allocator_, shader::ShaderParameterLayoutOf<render::MeshPassParameters>(), stages,
        BindingNames(), &reason, &IsOutsideMeshMap);
    auto pool = render::ShaderResourceMap::Build(
        allocator_, shader::ShaderParameterLayoutOf<render::VirtualShadowDrawParameters>(), stages,
        BindingNames(), &reason, &IsOutsidePoolMap);
    if (!test_.Check(slotMap && mesh && pool, "the pool depth shaders have their resources")) {
        printf("    %s\n", reason != nullptr ? reason : "no reason");
        return false;
    }

    slotMap_ = slotMap.Value();
    auto meshMap = UniquePtr<render::ShaderResourceMap>::TryMake(allocator_, Move(mesh.Value()));
    auto poolMap = UniquePtr<render::ShaderResourceMap>::TryMake(allocator_, Move(pool.Value()));
    if (!test_.Check(meshMap && poolMap, "the resource maps allocate")) {
        return false;
    }

    meshMap_ = Move(meshMap.Value());
    poolMap_ = Move(poolMap.Value());
    return true;
}

Result<graphics::PipelineHandle>
VirtualShadowTestPass::FindPipeline(render::PipelineCache& cache,
                                    Span<const graphics::VertexAttribute> attributes,
                                    Span<const graphics::VertexStream> streams,
                                    const graphics::RasterState& raster) const noexcept {
    render::GraphicsPipelineRequest request;
    request.set = shaders_;
    request.vertexEntry = vertexEntry_;
    request.pixelEntry = pixelEntry_;
    request.state.layout.attributes = attributes;
    request.state.layout.streams = streams;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.raster = raster;
    request.state.drawConstantBytes = sizeof(render::MeshDrawConstants);
    request.state.bindings = virtual_shadow_test_pass::BindingNames();
    return cache.FindOrCreate(request);
}

bool VirtualShadowTestPass::MakeValues(render::RenderGraph& graph,
                                       const render::VirtualShadowPageBuffers& pages,
                                       const render::VirtualShadowMeshList& list,
                                       render::GraphBufferView scene,
                                       const render::SharedConstantBindings& bindings,
                                       VirtualShadowTestPassValues& out) const noexcept {
    graphics::TextureViewDesc depthsDesc;
    depthsDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    depthsDesc.mipCount = 1;
    depthsDesc.access = graphics::ViewAccess::ReadWrite;
    graphics::BufferViewDesc tableDesc;
    tableDesc.kind = graphics::BufferViewKind::Raw;
    auto depths = graph.CreateTextureView(pages.depths, depthsDesc);
    auto table = graph.CreateBufferView(pages.table, tableDesc);
    out.mesh = graph.AllocateParameters<render::MeshPassParameters>();
    out.pool = graph.AllocateParameters<render::VirtualShadowDrawParameters>();
    if (!test_.Check(depths && table && out.mesh != nullptr && out.pool != nullptr,
                     "the draw resources are made")) {
        return false;
    }

    out.slotMap = &slotMap_;
    out.meshMap = meshMap_.Get();
    out.poolMap = poolMap_.Get();
    out.bindings = &bindings;
    out.list = list;
    out.mesh->sceneResources.instanceData.view = scene;
    out.mesh->sceneResources.instanceIndices.view = list.instances;
    out.pool->virtualShadowMaps.view = pages.maps;
    out.pool->virtualShadowTable.view = table.Value();
    out.pool->virtualShadowDepths.view = depths.Value();
    return true;
}

void VirtualShadowTestPass::Declare(render::GraphPassAccesses& accesses,
                                    const VirtualShadowTestPassValues& values) noexcept {
    using namespace virtual_shadow_test_pass;
    constexpr uint32 Largest = VirtualShadowLargeWindowPages * VirtualShadowPageTexels;
    accesses.EmptyTarget({Largest, Largest})
        .Buffer(values.list.arguments, graphics::ResourceAccess::IndirectArgs)
        .BufferView(values.mesh->sceneResources.instanceData.view,
                    graphics::ResourceAccess::SrvGraphics)
        .BufferView(values.list.instances, graphics::ResourceAccess::SrvGraphics)
        .BufferView(values.pool->virtualShadowMaps.view, graphics::ResourceAccess::SrvGraphics)
        .BufferView(values.pool->virtualShadowTable.view, graphics::ResourceAccess::SrvGraphics)
        .TextureView(values.pool->virtualShadowDepths.view, graphics::ResourceAccess::UavGraphics);
}

void VirtualShadowTestPass::SetWindow(graphics::CommandContext& commands, uint32 size) noexcept {
    using namespace virtual_shadow_test_pass;
    const uint32 texels = WindowPages[size] * VirtualShadowPageTexels;
    graphics::Viewport viewport;
    viewport.width = static_cast<float>(texels);
    viewport.height = static_cast<float>(texels);
    graphics::ScissorRect scissor;
    scissor.width = texels;
    scissor.height = texels;
    commands.SetViewport(viewport);
    commands.SetScissor(scissor);
}

bool VirtualShadowTestPass::Bind(render::GraphPassContext& pass,
                                 const VirtualShadowTestPassValues& values, uint32 slot,
                                 render::MeshDrawConstants constants) noexcept {
    using namespace virtual_shadow_test_pass;
    graphics::CommandContext& commands = pass.Commands();
    constants.drawFlags |= slot << VirtualShadowMeshDrawShift;
    const bool bound = values.bindings->Apply(commands, *values.slotMap).IsOk() &&
                       pass.SetParameters(*values.meshMap, values.mesh).IsOk() &&
                       pass.SetParameters(*values.poolMap, values.pool).IsOk() &&
                       commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk();
    *values.failures += bound ? 0u : 1u;
    return bound;
}

} // namespace sandbox
#endif
