#include <Renderer/RadiaSurfaceGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererRadia.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <Shared/RadiaSceneLayout.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaSurfaceClearPassName("Renderer.RadiaSurfaceClear");
TraceScopeName RadiaSurfaceUpdatePassName("Renderer.RadiaSurfaceUpdate");

constexpr uint32 SurfaceAtlasCount = 4;
constexpr uint32 SurfaceUpdateVertices = 6;

// atlas 하나의 형식과 "표면 없음"의 값이다(Radia/RadiaSurfaceUpdate.rsf의 대상 0–3).
struct SurfaceAtlasInfo {
    const char* name = nullptr;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    graphics::ClearColor empty;
};

constexpr SurfaceAtlasInfo SurfaceAtlases[SurfaceAtlasCount] = {
    {"RadiaSurfaceDepth", graphics::PixelFormat::R16Unorm, {1.0f, 0.0f, 0.0f, 0.0f}},
    {"RadiaSurfaceAlbedo", graphics::PixelFormat::RGBA8Unorm, {0.0f, 0.0f, 0.0f, 0.0f}},
    {"RadiaSurfaceNormal", graphics::PixelFormat::RG8Unorm, {0.5f, 0.5f, 0.0f, 0.0f}},
    {"RadiaSurfaceEmissive", graphics::PixelFormat::RG11B10Ufloat, {0.0f, 0.0f, 0.0f, 0.0f}}};

// pass 람다가 값으로 잡는 기록이다.
struct SurfaceUpdateRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const RadiaSurfaceUpdateParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    RadiaSurfaceUpdateConstants constants;
    uint32 atlasSize = 0;
    uint32 pageCount = 0;
};

graphics::PipelineBindingNames SurfaceUpdateNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaSurfacePagesName;
    return names;
}

void ExecuteSurfaceUpdate(GraphPassContext& pass, const SurfaceUpdateRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const float side = static_cast<float>(record.atlasSize);
    commands.SetViewport(graphics::Viewport{0.0f, 0.0f, side, side, 0.0f, 1.0f});
    commands.SetScissor(graphics::ScissorRect{0, 0, record.atlasSize, record.atlasSize});
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        Log::Error(LogRenderer, "Renderer Radia surface cache update could not bind its constants "
                                "or tables; the captured pages are lost");
        return;
    }

    commands.Draw(SurfaceUpdateVertices, record.pageCount);
}

Result<graphics::PipelineHandle>
FindSurfaceUpdatePipeline(const SceneGpuFrame& frame, const RadiaSurfaceShaders& opened) noexcept {
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = opened.vertexEntry;
    request.pixelEntry = opened.pixel.entry;
    request.state.bindings = SurfaceUpdateNames();
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = SurfaceAtlasCount;
    for (uint32 index = 0; index < SurfaceAtlasCount; ++index) {
        request.state.colorFormats[index] = SurfaceAtlases[index].format;
    }

    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(RadiaSurfaceUpdateConstants);
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer Radia surface cache update pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

constexpr uint32 PackCoordinates(uint32 x, uint32 y) noexcept {
    return x | (y << 16u);
}

} // namespace

Result<void> OpenRadiaSurfaceShaders(Allocator& allocator, ShaderSet& shaders,
                                     RadiaSurfaceShaders& out) noexcept {
    auto vertex = shaders.FindEntry(RadiaSurfaceUpdateVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto pixel =
        post_pass::OpenPass(allocator, shaders, RadiaSurfaceUpdatePixelType, 0,
                            shader::ShaderParameterLayoutOf<RadiaSurfaceUpdateParameters>(),
                            SurfaceUpdateNames(), vertex.Value());
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixel = Move(pixel.Value());
    return Result<void>::Success();
}

void RadiaSurfaceGpu::SetShaders(RadiaSurfaceShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
}

Result<void> RadiaSurfaceGpu::Prepare(const SceneGpuFrame& frame, RendererRadia& radia,
                                      RenderSceneId scene) noexcept {
    if (!radia.IsActive() || !shaders_.IsOpen()) {
        Release(frame.retired);
        return Result<void>::Success();
    }

    RadiaScene* source = radia.FindScene(scene);
    if (source == nullptr) {
        return Result<void>::Success();
    }

    SceneEntry* entry = Find(scene);
    if (entry == nullptr) {
        if (source->SurfaceCache().Captures().IsEmpty()) {
            return Result<void>::Success();
        }

        SceneEntry added;
        added.scene = scene;
        if (auto pushed = scenes_.TryPushBack(added); !pushed) {
            return pushed;
        }

        entry = &scenes_.Last();
    }

    if (entry->preparedFrame == frame.number) {
        return Result<void>::Success();
    }

    const uint32 size = source->SurfaceCache().AtlasPages() * RadiaPhysicalPageSize;
    const bool resized = entry->size != size;
    if (!resized) {
        auto imported = ImportAtlases(frame, *entry);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        if (imported.Value()) {
            entry->preparedFrame = frame.number;
            return Result<void>::Success();
        }

        // 있던 페이지의 내용을 잃었다. 크기가 바뀐 때는 카드 쪽이 이미 모두 다시 놓았다.
        source->SurfaceCache().InvalidateKept();
    }

    if (auto created = CreateAtlases(frame, size, *entry); !created) {
        entry->Release(frame.retired);
        return created;
    }

    entry->preparedFrame = frame.number;
    return Result<void>::Success();
}

Result<bool> RadiaSurfaceGpu::ImportAtlases(const SceneGpuFrame& frame,
                                            SceneEntry& entry) noexcept {
    for (const RenderHandle& handle : entry.handles) {
        auto state = frame.handles.State(handle);
        if (handle.IsNull() || !state || state.Value() != RenderResourceState::Ready) {
            return Result<bool>::Success(false);
        }
    }

    for (uint32 index = 0; index < AtlasCount; ++index) {
        auto texture = frame.graph.ImportTexture(entry.handles[index], SurfaceAtlases[index].name);
        if (!texture) {
            return Result<bool>::Failure(texture.Error());
        }

        entry.textures[index] = texture.Value();
    }

    return Result<bool>::Success(true);
}

Result<void> RadiaSurfaceGpu::CreateAtlases(const SceneGpuFrame& frame, uint32 size,
                                            SceneEntry& entry) noexcept {
    static_assert(AtlasCount == SurfaceAtlasCount);
    entry.Release(frame.retired);
    GraphPassAccesses accesses(frame.graph);
    for (uint32 index = 0; index < AtlasCount; ++index) {
        const SurfaceAtlasInfo& info = SurfaceAtlases[index];
        graphics::TextureDesc desc;
        desc.width = size;
        desc.height = size;
        desc.format = info.format;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto texture = frame.graph.CreateTexture(desc, info.name);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        entry.textures[index] = texture.Value();
        accesses.RenderTarget(texture.Value(), GraphLoadAction::Clear, info.empty);
    }

    auto cleared =
        frame.graph.AddPass(RadiaSurfaceClearPassName, GraphPassKind::Raster, GraphPassFlags::None,
                            accesses, [](GraphPassContext&) noexcept {});
    if (!cleared) {
        return Result<void>::Failure(cleared.Error());
    }

    for (uint32 index = 0; index < AtlasCount; ++index) {
        auto exported =
            frame.graph.ExportTexture(entry.textures[index], graphics::ResourceAccess::SrvCompute);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        entry.handles[index] = exported.Value();
    }

    entry.size = size;
    return Result<void>::Success();
}

Result<void> RadiaSurfaceGpu::RecordUpdate(const SceneGpuFrame& frame, const RadiaScene& radiaScene,
                                           RadiaDilation dilation,
                                           const RadiaCaptureTargets& targets,
                                           RenderSceneId scene) noexcept {
    const SceneEntry* entry = Find(scene);
    if (!shaders_.IsOpen() || entry == nullptr || entry->preparedFrame != frame.number) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Span<const RadiaCapture> captures = radiaScene.SurfaceCache().Captures();
    if (captures.IsEmpty()) {
        return Result<void>::Success();
    }

    auto pages = frame.graph.Arena().TryNewArray<shader::ShaderUint4>(captures.Size());
    if (!pages) {
        return Result<void>::Failure(pages.Error());
    }

    for (usize index = 0; index < captures.Size(); ++index) {
        const RadiaCapture& capture = captures[index];
        const RadiaMeshCards& owner = radiaScene.MeshCards(radiaScene.Card(capture.card).meshCards);
        const bool dilated = dilation == RadiaDilation::All ||
                             (dilation == RadiaDilation::MostlyTwoSided && owner.mostlyTwoSided);
        pages.Value()[index] =
            shader::ShaderUint4{PackCoordinates(capture.target.x, capture.target.y),
                                PackCoordinates(capture.source.x, capture.source.y),
                                PackCoordinates(capture.target.width, capture.target.height),
                                dilated ? RadiaSurfacePageDilated : 0u};
    }

    auto pipeline = FindSurfaceUpdatePipeline(frame, shaders_);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    const Span<const shader::ShaderUint4> contents(pages.Value().Data(), captures.Size());
    graphics::BufferDesc pageDesc;
    pageDesc.size = contents.Size() * sizeof(shader::ShaderUint4);
    pageDesc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = frame.graph.CreateBuffer(pageDesc, "RadiaSurfacePages");
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    if (auto uploaded = frame.graph.UploadBuffer(buffer.Value(), engine_compute::BytesOf(contents));
        !uploaded) {
        return Result<void>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Uint;
    auto view = frame.graph.CreateBufferView(buffer.Value(), viewDesc);
    auto* parameters = frame.graph.AllocateParameters<RadiaSurfaceUpdateParameters>();
    if (!view || parameters == nullptr) {
        return Result<void>::Failure(!view ? view.Error() : ErrorCode::OutOfMemory);
    }

    parameters->radiaSurfacePages.view = view.Value();
    GraphTextureView captured[RadiaCaptureColorCount + 1];
    for (uint32 index = 0; index <= RadiaCaptureColorCount; ++index) {
        const GraphTexture texture =
            index < RadiaCaptureColorCount ? targets.colors[index] : targets.depth;
        auto read = frame.graph.CreateTextureView(texture, graphics::TextureViewDesc{});
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        captured[index] = read.Value();
    }

    parameters->radiaCapturedAlbedo.view = captured[0];
    parameters->radiaCapturedNormal.view = captured[1];
    parameters->radiaCapturedEmissive.view = captured[2];
    parameters->radiaCapturedDepth.view = captured[3];

    GraphPassAccesses accesses(frame.graph);
    for (const GraphTexture& texture : entry->textures) {
        GraphColorTarget color;
        color.texture = texture;
        color.load = GraphLoadAction::Load;
        accesses.ColorTarget(color);
    }

    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<RadiaSurfaceUpdateParameters>(), parameters,
            shaders_.pixel.map.Get());
        !collected) {
        return collected;
    }

    SurfaceUpdateRecord record;
    record.resourceMap = shaders_.pixel.map.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    const float texel = 1.0f / static_cast<float>(entry->size);
    record.constants.surfaceUpdateAtlas = shader::ShaderFloat4{texel, texel, 0.0f, 0.0f};
    record.atlasSize = entry->size;
    record.pageCount = static_cast<uint32>(captures.Size());
    auto added = frame.graph.AddPass(
        RadiaSurfaceUpdatePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteSurfaceUpdate(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

bool RadiaSurfaceGpu::FindBinding(RenderSceneId scene, uint64 frameNumber,
                                  RadiaSurfaceBinding& out) const noexcept {
    out = RadiaSurfaceBinding{};
    const SceneEntry* entry = Find(scene);
    if (entry == nullptr || entry->preparedFrame != frameNumber) {
        return false;
    }

    out.depth = entry->textures[0];
    out.albedo = entry->textures[1];
    out.normal = entry->textures[2];
    out.emissive = entry->textures[3];
    out.size = entry->size;
    return true;
}

RadiaSurfaceHandles RadiaSurfaceGpu::Handles(RenderSceneId scene) const noexcept {
    RadiaSurfaceHandles out;
    if (const SceneEntry* entry = Find(scene); entry != nullptr) {
        out.depth = entry->handles[0];
        out.albedo = entry->handles[1];
        out.normal = entry->handles[2];
        out.emissive = entry->handles[3];
    }

    return out;
}

void RadiaSurfaceGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index].scene == scene) {
            scenes_[index].Release(retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

void RadiaSurfaceGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (SceneEntry& entry : scenes_) {
        entry.Release(retired);
    }

    scenes_.Clear();
}

void RadiaSurfaceGpu::SceneEntry::Release(Array<RenderHandle>& retired) noexcept {
    for (RenderHandle& handle : handles) {
        HandBackResource(handle, retired, "Radia surface cache atlas");
    }

    size = 0;
    preparedFrame = NumericLimits<uint64>::Max();
}

RadiaSurfaceGpu::SceneEntry* RadiaSurfaceGpu::Find(RenderSceneId scene) noexcept {
    for (SceneEntry& entry : scenes_) {
        if (entry.scene == scene) {
            return &entry;
        }
    }

    return nullptr;
}

const RadiaSurfaceGpu::SceneEntry* RadiaSurfaceGpu::Find(RenderSceneId scene) const noexcept {
    for (const SceneEntry& entry : scenes_) {
        if (entry.scene == scene) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::render
