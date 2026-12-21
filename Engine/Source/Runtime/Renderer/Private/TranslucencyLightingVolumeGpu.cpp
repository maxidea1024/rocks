#include <Renderer/TranslucencyLightingVolumeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 반투명 조명 볼륨 clear·표본 대조 pass다(Docs/Design/Renderer 52.5절 TLV1).
namespace rocks::render {

namespace {

TraceScopeName TranslucencyLightingVolumeClearPassName("Renderer.TranslucencyLightingVolumeClear");
TraceScopeName TranslucencyLightingVolumeProbePassName("Renderer.TranslucencyLightingVolumeProbe");

// clear CS의 이름 표다(쓰기 텍스처 slot 0–3 — 원문 선언).
graphics::PipelineBindingNames TranslucencyLightingVolumeClearBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "ambientInnerTarget";
    names.writableTextures[1] = "ambientOuterTarget";
    names.writableTextures[2] = "directionalInnerTarget";
    names.writableTextures[3] = "directionalOuterTarget";
    return names;
}

// 표본 대조 CS의 이름 표다(버퍼 view slot 0 표본 입력, 쓰기 버퍼 slot 0 결과).
graphics::PipelineBindingNames TranslucencyLightingVolumeProbeBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "translucencyVolumeProbeInputs";
    names.writableBuffers[0] = "translucencyVolumeProbeResults";
    return names;
}

// pass 람다가 값으로 잡는 기록이다(root 상수는 표본 대조 CS만 — clear는 없다).
template <typename Parameters>
struct TranslucencyLightingVolumeRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    TranslucencyLightingVolumeProbeConstants constants{};
    bool rootConstants = false;
    ComputeGroupCount groups;
    const char* what = "";
    uint32* failures = nullptr;
};

template <typename Parameters>
Result<void> AddTranslucencyLightingVolumeDispatch(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
    const ShaderResourceMap& resourceMap, const graphics::PipelineBindingNames& names,
    const Parameters* parameters, const TranslucencyLightingVolumeProbeConstants* constants,
    ComputeGroupCount groups, TraceScopeName& name, const char* what) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes =
        constants != nullptr ? static_cast<uint32>(sizeof(TranslucencyLightingVolumeProbeConstants))
                             : 0;
    request.state.bindings = names;
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer translucency lighting volume {Pass} pipeline could not be created: "
                   "{Error}",
                   what, ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(accesses, GraphPassKind::Compute,
                                                  shader::ShaderParameterLayoutOf<Parameters>(),
                                                  parameters, &resourceMap);
        !collected) {
        return collected;
    }

    TranslucencyLightingVolumeRecord<Parameters> record;
    record.resourceMap = &resourceMap;
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.rootConstants = constants != nullptr;
    if (constants != nullptr) {
        record.constants = *constants;
    }

    record.groups = groups;
    record.what = what;
    record.failures = failures.Value();
    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            bool bound = pass.SetParameters(*record.resourceMap, record.parameters).IsOk();
            if (bound && record.rootConstants) {
                bound =
                    commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
            }

            if (!bound) {
                // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 내용은 정의되지 않는다).
                if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer translucency lighting volume {Pass} could not bind its "
                               "resources; the volume contents are undefined",
                               record.what);
                }

                return;
            }

            commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<GraphTextureView> TranslucencyLightingVolumeWriteView(RenderGraph& graph,
                                                             GraphTexture texture) noexcept {
    graphics::TextureViewDesc desc;
    desc.access = graphics::ViewAccess::ReadWrite;
    return graph.CreateTextureView(texture, desc);
}

} // namespace

graphics::SamplerDesc TranslucencyLightingVolumeSampler() noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = graphics::Filter::Bilinear;
    sampler.addressU = graphics::AddressMode::Clamp;
    sampler.addressV = graphics::AddressMode::Clamp;
    sampler.addressW = graphics::AddressMode::Clamp;
    return sampler;
}

Result<void> OpenTranslucencyLightingVolume(Allocator& allocator, ShaderSet& shaders,
                                            TranslucencyLightingVolumeShaders& out) noexcept {
    TranslucencyLightingVolumeShaders opened;
    const auto build = [&](shader::ShaderTypeName type, const shader::ShaderParameterLayout& layout,
                           const graphics::PipelineBindingNames& names, uint32& entryOut,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
        if (!built) {
            Log::Error(LogRenderer,
                       "Renderer translucency lighting volume {Type} resource map failed: {Reason}",
                       type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        entryOut = entry.Value();
        map = Move(owned.Value());
        return Result<void>::Success();
    };

    if (auto built = build(
            TranslucencyLightingVolumeClearComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeClearParameters>(),
            TranslucencyLightingVolumeClearBindingNames(), opened.clearEntry, opened.clearMap);
        !built) {
        return built;
    }

    if (auto built = build(
            TranslucencyLightingVolumeProbeComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeProbeParameters>(),
            TranslucencyLightingVolumeProbeBindingNames(), opened.probeEntry, opened.probeMap);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

bool TranslucencyLightingVolumeSupported(graphics::Device& device) noexcept {
    return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(TranslucencyLightingVolumeFormat),
                                        graphics::PixelFormatCaps::StorageWrite);
}

Result<TranslucencyLightingVolumeTextures>
AddTranslucencyLightingVolumeClearPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const TranslucencyLightingVolumeShaders& opened,
                                       int32 dim) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    if (!opened.IsOpen() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    TranslucencyLightingVolumeTextures textures;
    auto* parameters = graph.AllocateParameters<TranslucencyLightingVolumeClearParameters>();
    if (parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    GraphTextureUavParameter<
        shader::ShaderRWTexture3D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>* targets[] = {
        &parameters->ambientInnerTarget, &parameters->ambientOuterTarget,
        &parameters->directionalInnerTarget, &parameters->directionalOuterTarget};
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        auto ambient = graph.CreateTexture(desc, "TranslucentVolumeAmbient");
        auto directional = graph.CreateTexture(desc, "TranslucentVolumeDirectional");
        if (!ambient || !directional) {
            return ResultType::Failure(!ambient ? ambient.Error() : directional.Error());
        }

        auto ambientWrite = TranslucencyLightingVolumeWriteView(graph, ambient.Value());
        auto directionalWrite = TranslucencyLightingVolumeWriteView(graph, directional.Value());
        if (!ambientWrite || !directionalWrite) {
            return ResultType::Failure(!ambientWrite ? ambientWrite.Error()
                                                     : directionalWrite.Error());
        }

        textures.ambient[cascade] = ambient.Value();
        textures.directional[cascade] = directional.Value();
        targets[cascade]->view = ambientWrite.Value();
        targets[TranslucencyLightingVolumeCascadeCount + cascade]->view = directionalWrite.Value();
    }

    const uint32 groups =
        (static_cast<uint32>(dim) + TranslucencyLightingVolumeClearGroupSize - 1) /
        TranslucencyLightingVolumeClearGroupSize;
    if (auto added = AddTranslucencyLightingVolumeDispatch(
            graph, cache, shaders, opened.clearEntry, *opened.clearMap,
            TranslucencyLightingVolumeClearBindingNames(), parameters, nullptr,
            ComputeGroupCount{groups, groups, groups}, TranslucencyLightingVolumeClearPassName,
            "clear");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(textures);
}

Result<TranslucencyLightingVolumeTextures>
CreateTranslucencyLightingVolumeBlack(RenderGraph& graph) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = 1;
    desc.height = 1;
    desc.depth = 1;
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Sampled;
    auto black = graph.CreateTexture(desc, "TranslucentVolumeBlack");
    if (!black) {
        return ResultType::Failure(black.Error());
    }

    // RGBA16Float 0 한 texel(8 byte)이다.
    const uint8 zero[8] = {};
    if (auto uploaded =
            graph.UploadTexture(black.Value(), 0, Span<const uint8>(zero, sizeof(zero)));
        !uploaded) {
        return ResultType::Failure(uploaded.Error());
    }

    TranslucencyLightingVolumeTextures textures;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        textures.ambient[cascade] = black.Value();
        textures.directional[cascade] = black.Value();
    }

    return ResultType::Success(textures);
}

void FillTranslucencyLightingVolumeResources(const TranslucencyLightingVolumeTextures& textures,
                                             TranslucencyLightingVolumeResources& out) noexcept {
    const SamplerOverride sampler = SamplerOverride::Of(TranslucencyLightingVolumeSampler());
    out.ambientInner.texture = textures.ambient[0];
    out.ambientInner.sampler = sampler;
    out.ambientOuter.texture = textures.ambient[1];
    out.ambientOuter.sampler = sampler;
    out.directionalInner.texture = textures.directional[0];
    out.directionalInner.sampler = sampler;
    out.directionalOuter.texture = textures.directional[1];
    out.directionalOuter.sampler = sampler;
}

Result<void>
AddTranslucencyLightingVolumeProbePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const TranslucencyLightingVolumeShaders& opened,
                                       const TranslucencyLightingVolumeTextures& textures,
                                       const TranslucencyLightingVolumeConstants& space,
                                       GraphBufferView inputs, uint32 count,
                                       GraphBufferView results) noexcept {
    if (!opened.IsOpen() || count == 0 || inputs.IsNull() || results.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = graph.AllocateParameters<TranslucencyLightingVolumeProbeParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    FillTranslucencyLightingVolumeResources(textures, parameters->translucencyLightingVolume);
    parameters->translucencyVolumeProbeInputs.view = inputs;
    parameters->translucencyVolumeProbeResults.view = results;
    TranslucencyLightingVolumeProbeConstants constants{};
    constants.probeMinInner = space.translucencyLightingVolumeMinInner;
    constants.probeMinOuter = space.translucencyLightingVolumeMinOuter;
    constants.probeInvSizeInner = space.translucencyLightingVolumeInvSizeInner;
    constants.probeInvSizeOuter = space.translucencyLightingVolumeInvSizeOuter;
    constants.probeParameters = space.translucencyLightingVolumeParameters;
    constants.probeControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    return AddTranslucencyLightingVolumeDispatch(
        graph, cache, shaders, opened.probeEntry, *opened.probeMap,
        TranslucencyLightingVolumeProbeBindingNames(), parameters, &constants,
        WrapGroupCount(GroupsFor(count, TranslucencyVolumeProbeGroupSize)),
        TranslucencyLightingVolumeProbePassName, "probe");
}

} // namespace rocks::render
