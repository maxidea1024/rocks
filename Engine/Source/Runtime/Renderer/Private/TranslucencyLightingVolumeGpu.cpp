#include <Renderer/TranslucencyLightingVolumeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderBase/ClearResources.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 반투명 조명 볼륨 clear·표본 대조 pass(Docs/Design/Renderer 52.5절 TLV1)와 광원 주입 pass(52.6절
// TLV2)다.
namespace rocks::render {

namespace {

TraceScopeName TranslucencyLightingVolumeClearPassName("Renderer.TranslucencyLightingVolumeClear");
TraceScopeName TranslucencyLightingVolumeProbePassName("Renderer.TranslucencyLightingVolumeProbe");
TraceScopeName
    TranslucencyLightingVolumeInjectPassName("Renderer.TranslucencyLightingVolumeInject");
TraceScopeName
    TranslucencyLightingVolumeFilterPassName("Renderer.TranslucencyLightingVolumeFilter");
TraceScopeName TranslucencyLightingVolumeAmbientCubemapPassName(
    "Renderer.TranslucencyLightingVolumeAmbientCubemap");
TraceScopeName
    TranslucencyLightingVolumeTemporalPassName("Renderer.TranslucencyLightingVolumeTemporal");
TraceScopeName TranslucencyVolumeMarkClearPassName("Renderer.TranslucencyVolumeMarkClear");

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

// 주입 CS의 이름 표다(버퍼 view slot 0·1 광원 데이터·light grid — grid는 읽지 않아 지도에 없다,
// slot 2 항목, slot 3 HV AVSM 버퍼 — 52.8절 TLV3b, 쓰기 텍스처 slot 0·1 새 ambient·directional).
graphics::PipelineBindingNames TranslucencyLightingVolumeInjectBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "forwardLight_lightData";
    names.bufferViews[1] = "forwardLight_lightGrid";
    names.bufferViews[2] = "translucencyVolumeInjectEntries";
    names.bufferViews[3] = HeterogeneousVolumeShadowAvsmName;
    names.bufferViews[4] = "volumeLightmapConstants";
    // 5는 표지된 voxel 목록이다(간접 주입만).
    names.bufferViews[6] = "forwardLight_virtualShadowPages";
    names.writableTextures[0] = "ambientTarget";
    names.writableTextures[1] = "directionalTarget";
    return names;
}

// 필터 CS의 이름 표다(쓰기 텍스처 slot 0·1 새 ambient·directional).
graphics::PipelineBindingNames TranslucencyLightingVolumeFilterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "ambientTarget";
    names.writableTextures[1] = "directionalTarget";
    return names;
}

// temporal CS의 이름 표다(쓰기 텍스처 slot 0·1 새 ambient·directional).
graphics::PipelineBindingNames TranslucencyLightingVolumeTemporalBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "ambientTarget";
    names.writableTextures[1] = "directionalTarget";
    return names;
}

// ambient cubemap 주입 CS의 이름 표다(쓰기 텍스처 slot 0 새 ambient).
graphics::PipelineBindingNames TranslucencyLightingVolumeAmbientCubemapBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "ambientTarget";
    return names;
}

// 주입 indirect 갈래의 이름 표다(주입 CS 표 + 버퍼 view slot 5 표지된 voxel 목록 — 52.11절
// TLV5b3).
graphics::PipelineBindingNames TranslucencyLightingVolumeInjectIndirectBindingNames() noexcept {
    graphics::PipelineBindingNames names = TranslucencyLightingVolumeInjectBindingNames();
    names.bufferViews[5] = "translucencyVolumeMarkedVoxels";
    return names;
}

// 표지 소비 CS 넷의 이름 표다(52.11절 TLV5b3 — RendererShaderTypes.h 선언 주석과 같은 slot).
graphics::PipelineBindingNames TranslucencyVolumeMarkDilateBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "dilateTarget";
    return names;
}

graphics::PipelineBindingNames TranslucencyVolumeMarkGatherBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = "gatherVoxels";
    return names;
}

graphics::PipelineBindingNames TranslucencyVolumeMarkArgsBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "argsVoxels";
    names.writableBuffers[0] = "argsTarget";
    return names;
}

graphics::PipelineBindingNames TranslucencyVolumeMarkCopyBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "ambientTarget";
    names.writableTextures[1] = "directionalTarget";
    return names;
}

// 표지 소비 퍼뮤테이션 id다(Bool 차원 하나 — 1이 켬).
constexpr uint32 TranslucencyVolumeMarkPermutationOn = 1;
// 간접 인자 uint 수(x·y·z 그룹)와 표지 CS group 한 변(4³)이다.
constexpr uint32 TranslucencyVolumeMarkArgumentCount = 3;
constexpr uint32 TranslucencyVolumeMarkGroupSize = 4;

// pass 람다가 값으로 잡는 기록이다(root 상수는 표본 대조·필터·ambient cubemap CS — clear는 없다).
template <typename Parameters, typename Constants>
struct TranslucencyLightingVolumeRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const Parameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    Constants constants{};
    bool rootConstants = false;
    ComputeGroupCount groups;
    const char* what = "";
    uint32* failures = nullptr;
};

template <typename Parameters, typename Constants>
Result<void> AddTranslucencyLightingVolumeDispatch(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, uint32 entry,
    const ShaderResourceMap& resourceMap, const graphics::PipelineBindingNames& names,
    const Parameters* parameters, const Constants* constants, ComputeGroupCount groups,
    TraceScopeName& name, const char* what) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry;
    request.state.drawConstantBytes =
        constants != nullptr ? static_cast<uint32>(sizeof(Constants)) : 0;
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

    TranslucencyLightingVolumeRecord<Parameters, Constants> record;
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
                                            const SharedConstantSlotTable& slots,
                                            TranslucencyLightingVolumeShaders& out) noexcept {
    TranslucencyLightingVolumeShaders opened;
    const auto build = [&](shader::ShaderTypeName type, const shader::ShaderParameterLayout& layout,
                           const graphics::PipelineBindingNames& names, uint32& entryOut,
                           UniquePtr<ShaderResourceMap>& map,
                           uint32 permutation = 0) noexcept -> Result<void> {
        auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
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

    if (auto built = build(
            TranslucencyLightingVolumeInjectComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeInjectParameters>(),
            TranslucencyLightingVolumeInjectBindingNames(), opened.injectEntry, opened.injectMap);
        !built) {
        return built;
    }

    if (auto built = build(
            TranslucencyLightingVolumeFilterComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeFilterParameters>(),
            TranslucencyLightingVolumeFilterBindingNames(), opened.filterEntry, opened.filterMap);
        !built) {
        return built;
    }

    if (auto built = build(
            TranslucencyLightingVolumeAmbientCubemapComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeAmbientCubemapParameters>(),
            TranslucencyLightingVolumeAmbientCubemapBindingNames(), opened.ambientCubemapEntry,
            opened.ambientCubemapMap);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyLightingVolumeTemporalComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeTemporalParameters>(),
                  TranslucencyLightingVolumeTemporalBindingNames(), opened.temporalEntry,
                  opened.temporalMap);
        !built) {
        return built;
    }

    // 표지 소비(52.11절 TLV5b3)의 퍼뮤테이션 갈래와 표지 CS 넷이다.
    if (auto built = build(
            TranslucencyLightingVolumeInjectComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeInjectParameters>(),
            TranslucencyLightingVolumeInjectIndirectBindingNames(), opened.injectIndirectEntry,
            opened.injectIndirectMap, TranslucencyVolumeMarkPermutationOn);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyLightingVolumeFilterComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeFilterParameters>(),
                  TranslucencyLightingVolumeFilterBindingNames(), opened.filterMarkEntry,
                  opened.filterMarkMap, TranslucencyVolumeMarkPermutationOn);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyLightingVolumeTemporalComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeTemporalParameters>(),
                  TranslucencyLightingVolumeTemporalBindingNames(), opened.temporalMarkEntry,
                  opened.temporalMarkMap, TranslucencyVolumeMarkPermutationOn);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyVolumeMarkDilateComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkDilateParameters>(),
                  TranslucencyVolumeMarkDilateBindingNames(), opened.markDilateEntry,
                  opened.markDilateMap);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyVolumeMarkGatherComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkGatherParameters>(),
                  TranslucencyVolumeMarkGatherBindingNames(), opened.markGatherEntry,
                  opened.markGatherMap);
        !built) {
        return built;
    }

    if (auto built = build(
            TranslucencyVolumeMarkIndirectArgsComputeType,
            shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkIndirectArgsParameters>(),
            TranslucencyVolumeMarkArgsBindingNames(), opened.markArgsEntry, opened.markArgsMap);
        !built) {
        return built;
    }

    if (auto built = build(TranslucencyVolumeMarkCopyComputeType,
                           shader::ShaderParameterLayoutOf<TranslucencyVolumeMarkCopyParameters>(),
                           TranslucencyVolumeMarkCopyBindingNames(), opened.markCopyEntry,
                           opened.markCopyMap);
        !built) {
        return built;
    }

    const auto buildSlotMap = [&](uint32 entry, SharedConstantSlotMap& out) noexcept {
        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry)};
        const char* reason = nullptr;
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer translucency lighting volume {Type} shared constant map failed: "
                       "{Reason}",
                       TranslucencyLightingVolumeInjectComputeType.name,
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        out = slotMap.Value();
        return Result<void>::Success();
    };
    if (auto built = buildSlotMap(opened.injectEntry, opened.injectSlotMap); !built) {
        return built;
    }

    if (auto built = buildSlotMap(opened.injectIndirectEntry, opened.injectIndirectSlotMap);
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
            TranslucencyLightingVolumeClearBindingNames(), parameters,
            static_cast<const TranslucencyLightingVolumeProbeConstants*>(nullptr),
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

namespace {

// 주입 pass 람다가 값으로 잡는 기록이다.
struct TranslucencyLightingVolumeInjectRecord {
    explicit TranslucencyLightingVolumeInjectRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const TranslucencyLightingVolumeInjectParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    TranslucencyLightingVolumeInjectConstants constants{};
    uint32 groups = 0;
    // 표지된 voxel 목록 갈래의 간접 인자다(null이면 Dim³ dispatch — 52.11절 TLV5b3).
    GraphBuffer arguments;
    uint32* failures = nullptr;
};

TraceScopeName TranslucencyVolumeMarkCopyPassName("Renderer.TranslucencyVolumeMarkCopy");

} // namespace

Result<TranslucencyLightingVolumeTextures> AddTranslucencyLightingVolumeInjectPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume, int32 dim,
    const TranslucencyLightingVolumeInjectInputs& inputs) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    if (!opened.IsOpen() || inputs.bindings == nullptr || inputs.injection == nullptr ||
        inputs.lightData.IsNull() || inputs.shadowAtlas.IsNull() ||
        inputs.lightProfileAtlas.IsNull() || inputs.cloudShadowMaps[0].IsNull() ||
        inputs.cloudShadowMaps[1].IsNull() || inputs.heterogeneousVolumeShadowMaps.IsNull() ||
        inputs.heterogeneousVolumeShadowAvsm.IsNull() || inputs.volumeLightmapConstants.IsNull() ||
        inputs.volumeLightmapStack.IsNull() || inputs.virtualShadows.pages.IsNull() ||
        dim < TranslucencyLightingVolumeMinDim || dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const TranslucencyLightingVolumeInjection& injection = *inputs.injection;
    const usize entryCount = injection.entries.Size() / TranslucencyLightingVolumeInjectEntryUints;
    for (const TranslucencyLightingVolumeInjectDispatch& dispatch : injection.dispatches) {
        if (dispatch.cascade >= TranslucencyLightingVolumeCascadeCount ||
            dispatch.entryCount == 0 ||
            usize{dispatch.firstEntry} + dispatch.entryCount > entryCount) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }
    }

    const TranslucencyVolumeMarkVoxelLists* marked = inputs.markedVoxels;
    if (marked != nullptr) {
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            if (marked->marks[cascade].IsNull() || marked->voxels[cascade].IsNull() ||
                marked->arguments[cascade].IsNull()) {
                return ResultType::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    TranslucencyLightingVolumeTextures current = volume;
    if (injection.dispatches.IsEmpty()) {
        return ResultType::Success(current);
    }

    auto entries =
        UploadUintBuffer(graph, injection.entries.View(), "TranslucentVolumeInjectEntries");
    if (!entries) {
        return ResultType::Failure(entries.Error());
    }

    const auto createPipeline = [&](uint32 entry, const graphics::PipelineBindingNames& names) {
        ComputePipelineRequest request;
        request.set = &shaders;
        request.computeEntry = entry;
        request.state.drawConstantBytes =
            static_cast<uint32>(sizeof(TranslucencyLightingVolumeInjectConstants));
        request.state.bindings = names;
        auto created = cache.FindOrCreate(request);
        if (!created) {
            Log::Error(LogRenderer,
                       "Renderer translucency lighting volume inject pipeline could not be "
                       "created: {Error}",
                       ErrorCodeName(created.Error()));
        }

        return created;
    };
    auto pipeline =
        createPipeline(opened.injectEntry, TranslucencyLightingVolumeInjectBindingNames());
    if (!pipeline) {
        return ResultType::Failure(pipeline.Error());
    }

    graphics::PipelineHandle indirectPipeline;
    if (marked != nullptr) {
        auto created = createPipeline(opened.injectIndirectEntry,
                                      TranslucencyLightingVolumeInjectIndirectBindingNames());
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        indirectPipeline = created.Value();
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return ResultType::Failure(failures.Error());
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    const uint32 groups =
        (static_cast<uint32>(dim) + TranslucencyLightingVolumeInjectGroupSize - 1) /
        TranslucencyLightingVolumeInjectGroupSize;
    const uint32 flags =
        (inputs.accurateRectLights ? TranslucencyLightingVolumeInjectFlagAccurateRect : 0u) |
        (inputs.injectDirectionalLightCsm ? TranslucencyLightingVolumeInjectFlagDirectionalCsm
                                          : 0u);
    // 같은 cascade의 이어진 dispatch(batch 묶음·따로 광원)는 pass 하나로 합친다(52.6절 개정 562 —
    // CS가 항목 종류를 가리지 않아 더하는 값은 같고 half 반올림 횟수만 줄어든다. 따로 광원마다
    // Dim³ pass와 새 텍스처 쌍을 쓰지 않는다).
    const usize dispatchCount = injection.dispatches.Size();
    for (usize index = 0; index < dispatchCount;) {
        TranslucencyLightingVolumeInjectDispatch dispatch = injection.dispatches[index];
        for (++index; index < dispatchCount; ++index) {
            const TranslucencyLightingVolumeInjectDispatch& next = injection.dispatches[index];
            // 표지가 있으면 batch 묶음과 따로 광원은 합치지 않는다(52.11절 TLV5b3 — 갈래가 다르다).
            if (next.cascade != dispatch.cascade ||
                next.firstEntry != dispatch.firstEntry + dispatch.entryCount ||
                (marked != nullptr && next.batched != dispatch.batched)) {
                break;
            }

            dispatch.entryCount += next.entryCount;
        }

        const bool indirect = marked != nullptr && dispatch.batched;
        auto* parameters = graph.AllocateParameters<TranslucencyLightingVolumeInjectParameters>();
        if (parameters == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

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

        // batch 묶음의 표지 갈래: 표지 0 voxel에 앞 값을 먼저 옮기고(UE typed UAV load 갈래의
        // "건드리지 않음"과 같은 결과) 표지 voxel은 아래 간접 dispatch가 쓴다.
        if (indirect) {
            auto* copy = graph.AllocateParameters<TranslucencyVolumeMarkCopyParameters>();
            if (copy == nullptr) {
                return ResultType::Failure(ErrorCode::OutOfMemory);
            }

            copy->copyMarks.texture = marked->marks[dispatch.cascade];
            copy->copyAmbient.texture = current.ambient[dispatch.cascade];
            copy->copyDirectional.texture = current.directional[dispatch.cascade];
            copy->ambientTarget.view = ambientWrite.Value();
            copy->directionalTarget.view = directionalWrite.Value();
            const uint32 copyGroups =
                GroupsFor(static_cast<uint32>(dim), TranslucencyVolumeMarkGroupSize);
            if (auto added = AddTranslucencyLightingVolumeDispatch(
                    graph, cache, shaders, opened.markCopyEntry, *opened.markCopyMap,
                    TranslucencyVolumeMarkCopyBindingNames(), copy,
                    static_cast<const TranslucencyLightingVolumeProbeConstants*>(nullptr),
                    ComputeGroupCount{copyGroups, copyGroups, copyGroups},
                    TranslucencyVolumeMarkCopyPassName, "mark copy");
                !added) {
                return ResultType::Failure(added.Error());
            }

            parameters->translucencyVolumeMarkedVoxels.view = marked->voxels[dispatch.cascade];
        }

        parameters->forwardLight.lightData.view = inputs.lightData;
        parameters->forwardLight.shadowAtlas.texture = inputs.shadowAtlas;
        parameters->forwardLight.virtualShadowPages.view = inputs.virtualShadows.pages;
        parameters->forwardLight.virtualShadowPool.texture = inputs.virtualShadows.pool;
        parameters->forwardLight.lightProfileAtlas.texture = inputs.lightProfileAtlas;
        parameters->forwardLight.lightProfileAtlas.sampler =
            SamplerOverride::Of(LightProfileAtlasSampler());
        parameters->cloudShadowMaps.map0.texture = inputs.cloudShadowMaps[0];
        parameters->cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
        parameters->cloudShadowMaps.map1.texture = inputs.cloudShadowMaps[1];
        parameters->cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
        parameters->heterogeneousVolumeShadowMaps.texture = inputs.heterogeneousVolumeShadowMaps;
        parameters->heterogeneousVolumeShadowMaps.sampler =
            SamplerOverride::Of(HeterogeneousVolumeShadowMapSampler());
        parameters->heterogeneousVolumeShadowAvsm.view = inputs.heterogeneousVolumeShadowAvsm;
        parameters->translucencyVolumeInjectEntries.view = entries.Value();
        parameters->volumeLightmapConstants.view = inputs.volumeLightmapConstants;
        parameters->volumeLightmapStack.texture = inputs.volumeLightmapStack;
        parameters->volumeLightmapStack.sampler = SamplerOverride::Of(VolumetricCloudSampler());
        parameters->previousAmbient.texture = current.ambient[dispatch.cascade];
        parameters->previousDirectional.texture = current.directional[dispatch.cascade];
        parameters->ambientTarget.view = ambientWrite.Value();
        parameters->directionalTarget.view = directionalWrite.Value();
        const ShaderResourceMap* resourceMap =
            indirect ? opened.injectIndirectMap.Get() : opened.injectMap.Get();
        GraphPassAccesses accesses(graph);
        if (auto collected = CollectGraphPassAccesses(
                accesses, GraphPassKind::Compute,
                shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeInjectParameters>(),
                parameters, resourceMap);
            !collected) {
            return ResultType::Failure(collected.Error());
        }

        TranslucencyLightingVolumeInjectRecord record(*inputs.bindings);
        record.slotMap = indirect ? opened.injectIndirectSlotMap : opened.injectSlotMap;
        record.resourceMap = resourceMap;
        record.parameters = parameters;
        record.pipeline = indirect ? indirectPipeline : pipeline.Value();
        record.constants.injectControl =
            shader::ShaderUint4{dispatch.cascade, dispatch.firstEntry, dispatch.entryCount, flags};
        record.groups = groups;
        if (indirect) {
            record.arguments = marked->arguments[dispatch.cascade];
            accesses.Buffer(record.arguments, graphics::ResourceAccess::IndirectArgs);
        }

        record.failures = failures.Value();
        auto added = graph.AddPass(
            TranslucencyLightingVolumeInjectPassName, GraphPassKind::Compute, GraphPassFlags::None,
            accesses, [record](GraphPassContext& pass) noexcept {
                graphics::CommandContext& commands = pass.Commands();
                commands.SetPipeline(record.pipeline);
                const bool bound =
                    record.bindings.Apply(commands, record.slotMap).IsOk() &&
                    pass.SetParameters(*record.resourceMap, record.parameters).IsOk() &&
                    commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
                if (!bound) {
                    // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 내용은 정의되지
                    // 않는다).
                    if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                        Log::Error(
                            LogRenderer,
                            "Renderer translucency lighting volume inject could not bind its "
                            "constants or resources; the volume contents are undefined");
                    }

                    return;
                }

                if (!record.arguments.IsNull()) {
                    commands.DispatchIndirect(pass.Buffer(record.arguments), 0);
                } else {
                    commands.Dispatch(record.groups, record.groups, record.groups);
                }
            });
        if (!added) {
            return ResultType::Failure(added.Error());
        }

        current.ambient[dispatch.cascade] = ambient.Value();
        current.directional[dispatch.cascade] = directional.Value();
    }

    return ResultType::Success(current);
}

Result<TranslucencyLightingVolumeTextures> AddTranslucencyLightingVolumeFilterPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume, int32 dim,
    const TranslucencyLightingVolumeMarkInputs* marks) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    if (!opened.IsOpen() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (marks != nullptr) {
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            if (marks->marks[cascade].IsNull()) {
                return ResultType::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    const uint32 groups =
        (static_cast<uint32>(dim) + TranslucencyLightingVolumeFilterGroupSize - 1) /
        TranslucencyLightingVolumeFilterGroupSize;
    const SamplerOverride sampler = SamplerOverride::Of(TranslucencyLightingVolumeSampler());
    TranslucencyLightingVolumeFilterConstants constants{};
    constants.filterControl =
        shader::ShaderFloat4{1.0f / static_cast<float>(dim), 0.0f, 0.0f, 0.0f};
    TranslucencyLightingVolumeTextures filtered = volume;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        auto* parameters = graph.AllocateParameters<TranslucencyLightingVolumeFilterParameters>();
        if (parameters == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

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

        parameters->filterAmbient.texture = volume.ambient[cascade];
        parameters->filterAmbient.sampler = sampler;
        parameters->filterDirectional.texture = volume.directional[cascade];
        parameters->filterDirectional.sampler = sampler;
        parameters->ambientTarget.view = ambientWrite.Value();
        parameters->directionalTarget.view = directionalWrite.Value();
        if (marks != nullptr) {
            parameters->filterMarks.texture = marks->marks[cascade];
        }

        if (auto added = AddTranslucencyLightingVolumeDispatch(
                graph, cache, shaders,
                marks != nullptr ? opened.filterMarkEntry : opened.filterEntry,
                marks != nullptr ? *opened.filterMarkMap : *opened.filterMap,
                TranslucencyLightingVolumeFilterBindingNames(), parameters, &constants,
                ComputeGroupCount{groups, groups, groups}, TranslucencyLightingVolumeFilterPassName,
                "filter");
            !added) {
            return ResultType::Failure(added.Error());
        }

        filtered.ambient[cascade] = ambient.Value();
        filtered.directional[cascade] = directional.Value();
    }

    return ResultType::Success(filtered);
}

Result<TranslucencyLightingVolumeTextures> AddTranslucencyLightingVolumeTemporalPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume,
    const TranslucencyLightingVolumeTextures& history,
    const TranslucencyLightingVolumeTemporalSpace& space, int32 dim,
    const TranslucencyLightingVolumeMarkInputs* marks) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    if (!opened.IsOpen() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        if (history.ambient[cascade].IsNull() || history.directional[cascade].IsNull() ||
            (marks != nullptr && marks->marks[cascade].IsNull())) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    const uint32 groups =
        (static_cast<uint32>(dim) + TranslucencyLightingVolumeTemporalGroupSize - 1) /
        TranslucencyLightingVolumeTemporalGroupSize;
    const float invDim = 1.0f / static_cast<float>(dim);
    TranslucencyLightingVolumeTextures blended = volume;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        auto* parameters = graph.AllocateParameters<TranslucencyLightingVolumeTemporalParameters>();
        if (parameters == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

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

        const Vec3d& currentMin = space.currentMin[cascade];
        const Vec3d& previousMin = space.previousMin[cascade];
        TranslucencyLightingVolumeTemporalConstants constants{};
        constants.currentMin =
            shader::ShaderFloat4{static_cast<float>(currentMin.x), static_cast<float>(currentMin.y),
                                 static_cast<float>(currentMin.z), invDim};
        constants.previousMin = shader::ShaderFloat4{static_cast<float>(previousMin.x),
                                                     static_cast<float>(previousMin.y),
                                                     static_cast<float>(previousMin.z), 0.0f};
        constants.temporalControl = shader::ShaderFloat4{
            static_cast<float>(space.previousVoxelSize[cascade]),
            static_cast<float>(space.currentVoxelSize[cascade]),
            static_cast<float>(space.historyWeight), static_cast<float>(cascade)};
        parameters->currentAmbient.texture = volume.ambient[cascade];
        parameters->currentDirectional.texture = volume.directional[cascade];
        parameters->historyAmbient.texture = history.ambient[cascade];
        parameters->historyDirectional.texture = history.directional[cascade];
        parameters->ambientTarget.view = ambientWrite.Value();
        parameters->directionalTarget.view = directionalWrite.Value();
        if (marks != nullptr) {
            // 직전 표지가 없으면 이번 표지가 자리를 채운다(읽지 않는다 — UE OrBlack3DIfNull).
            const bool hasMarkHistory = !marks->historyMarks[cascade].IsNull();
            parameters->temporalMarks.texture = marks->marks[cascade];
            parameters->temporalHistoryMarks.texture =
                hasMarkHistory ? marks->historyMarks[cascade] : marks->marks[cascade];
            constants.temporalMarkControl =
                shader::ShaderUint4{hasMarkHistory ? 1u : 0u, 0u, 0u, 0u};
        }

        if (auto added = AddTranslucencyLightingVolumeDispatch(
                graph, cache, shaders,
                marks != nullptr ? opened.temporalMarkEntry : opened.temporalEntry,
                marks != nullptr ? *opened.temporalMarkMap : *opened.temporalMap,
                TranslucencyLightingVolumeTemporalBindingNames(), parameters, &constants,
                ComputeGroupCount{groups, groups, groups},
                TranslucencyLightingVolumeTemporalPassName, "temporal");
            !added) {
            return ResultType::Failure(added.Error());
        }

        blended.ambient[cascade] = ambient.Value();
        blended.directional[cascade] = directional.Value();
    }

    return ResultType::Success(blended);
}

Result<TranslucencyLightingVolumeTextures> AddTranslucencyLightingVolumeAmbientCubemapPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeShaders& opened,
    const TranslucencyLightingVolumeTextures& volume, int32 dim,
    Span<const AmbientCubemapDraw> draws) noexcept {
    using ResultType = Result<TranslucencyLightingVolumeTextures>;
    if (!opened.IsOpen() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    for (const AmbientCubemapDraw& draw : draws) {
        if (draw.cubemap.IsNull()) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyLightingVolumeFormat;
    desc.usage = graphics::TextureUsage::Storage;
    const uint32 groups =
        (static_cast<uint32>(dim) + TranslucencyLightingVolumeInjectGroupSize - 1) /
        TranslucencyLightingVolumeInjectGroupSize;
    const SamplerOverride sampler = SamplerOverride::Of(SkyLightCubeSampler());
    TranslucencyLightingVolumeTextures injected = volume;
    for (const AmbientCubemapDraw& draw : draws) {
        TranslucencyLightingVolumeAmbientCubemapConstants constants{};
        constants.tintMulScale = shader::ShaderFloat4{draw.tintMulScale[0], draw.tintMulScale[1],
                                                      draw.tintMulScale[2], 0.0f};
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            auto* parameters =
                graph.AllocateParameters<TranslucencyLightingVolumeAmbientCubemapParameters>();
            if (parameters == nullptr) {
                return ResultType::Failure(ErrorCode::OutOfMemory);
            }

            auto ambient = graph.CreateTexture(desc, "TranslucentVolumeAmbient");
            if (!ambient) {
                return ResultType::Failure(ambient.Error());
            }

            auto ambientWrite = TranslucencyLightingVolumeWriteView(graph, ambient.Value());
            if (!ambientWrite) {
                return ResultType::Failure(ambientWrite.Error());
            }

            parameters->previousAmbient.texture = injected.ambient[cascade];
            parameters->ambientCubemap.texture = draw.cubemap;
            parameters->ambientCubemap.sampler = sampler;
            parameters->ambientTarget.view = ambientWrite.Value();
            if (auto added = AddTranslucencyLightingVolumeDispatch(
                    graph, cache, shaders, opened.ambientCubemapEntry, *opened.ambientCubemapMap,
                    TranslucencyLightingVolumeAmbientCubemapBindingNames(), parameters, &constants,
                    ComputeGroupCount{groups, groups, groups},
                    TranslucencyLightingVolumeAmbientCubemapPassName, "ambient cubemap");
                !added) {
                return ResultType::Failure(added.Error());
            }

            injected.ambient[cascade] = ambient.Value();
        }
    }

    return ResultType::Success(injected);
}

bool TranslucencyVolumeMarkSupported(graphics::Device& device) noexcept {
    const graphics::DeviceCaps& caps = device.Caps();
    return caps.features.pixelStores &&
           caps.limits.pixel.storageImages >= TranslucencyLightingVolumeCascadeCount &&
           graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(TranslucencyVolumeMarkFormat),
                                        graphics::PixelFormatCaps::StorageWrite);
}

namespace {

// 표지 clear pass 람다가 값으로 잡는 기록이다(그래프 arena).
struct TranslucencyVolumeMarkClear {
    GraphTextureView writes[TranslucencyLightingVolumeCascadeCount];
    uint32 dim = 0;
    uint32 failures = 0;
};

} // namespace

Result<TranslucencyVolumeMarkTextures> AddTranslucencyVolumeMarkClearPass(RenderGraph& graph,
                                                                          PipelineCache& cache,
                                                                          ShaderSet& engineShaders,
                                                                          int32 dim) noexcept {
    using ResultType = Result<TranslucencyVolumeMarkTextures>;
    if (dim < TranslucencyLightingVolumeMinDim || dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto clear = graph.Arena().TryNew<TranslucencyVolumeMarkClear>();
    if (!clear) {
        return ResultType::Failure(clear.Error());
    }

    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture3D;
    desc.width = static_cast<uint32>(dim);
    desc.height = static_cast<uint32>(dim);
    desc.depth = static_cast<uint32>(dim);
    desc.format = TranslucencyVolumeMarkFormat;
    desc.usage = graphics::TextureUsage::Storage;
    const char* const names[TranslucencyLightingVolumeCascadeCount] = {
        "TranslucencyLightVolume.InnerMarkTexture", "TranslucencyLightVolume.OuterMarkTexture"};
    TranslucencyVolumeMarkTextures textures;
    GraphPassAccesses accesses(graph);
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        auto mark = graph.CreateTexture(desc, names[cascade]);
        if (!mark) {
            return ResultType::Failure(mark.Error());
        }

        auto write = TranslucencyLightingVolumeWriteView(graph, mark.Value());
        if (!write) {
            return ResultType::Failure(write.Error());
        }

        textures.marks[cascade] = mark.Value();
        textures.writes[cascade] = write.Value();
        clear.Value()->writes[cascade] = write.Value();
        accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    }

    clear.Value()->dim = static_cast<uint32>(dim);
    ShaderSet* set = &engineShaders;
    PipelineCache* pipelines = &cache;
    TranslucencyVolumeMarkClear* record = clear.Value();
    auto added = graph.AddPass(
        TranslucencyVolumeMarkClearPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [set, pipelines, record](GraphPassContext& pass) noexcept {
            WritableTextureRegion region;
            region.width = record->dim;
            region.height = record->dim;
            region.depth = record->dim;
            for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
                auto cleared = ClearWritableTexture(pass.Device(), pass.Commands(), *set,
                                                    *pipelines, pass.View(record->writes[cascade]),
                                                    ClearValue::Uint(0, 0, 0, 0), region);
                if (!cleared && platform::AtomicFetchAdd(&record->failures, 1u) == 0) {
                    Log::Error(LogRenderer,
                               "Renderer translucency lighting volume mark textures could not be "
                               "cleared ({Error}); this frame's voxel marks are undefined",
                               ErrorCodeName(cleared.Error()));
                }
            }
        });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(textures);
}

namespace {

TraceScopeName TranslucencyVolumeMarkDilatePassName("Renderer.TranslucencyVolumeMarkDilate");
TraceScopeName TranslucencyVolumeMarkListClearPassName("Renderer.TranslucencyVolumeMarkListClear");
TraceScopeName TranslucencyVolumeMarkGatherPassName("Renderer.TranslucencyVolumeMarkGather");
TraceScopeName TranslucencyVolumeMarkArgsPassName("Renderer.TranslucencyVolumeMarkIndirectArgs");

// 목록 개수 칸을 0으로 지우는 pass다(UE AddClearUAVPass — 실패하면 그래프마다 Error 한 번).
Result<void> AddTranslucencyVolumeMarkListClear(RenderGraph& graph,
                                                GraphBufferView target) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    uint32* failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        TranslucencyVolumeMarkListClearPassName, GraphPassKind::Compute, GraphPassFlags::None,
        accesses, [target, failed](GraphPassContext& pass) noexcept {
            auto cleared = pass.Commands().ClearWritableBufferView(pass.View(target), 0u);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer translucency lighting volume marked voxel list could not be "
                           "cleared ({Error}); the marked voxel injection is undefined this frame",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<TranslucencyVolumeMarkVoxelLists> AddTranslucencyVolumeMarkGatherPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders, ShaderSet& engineShaders,
    const TranslucencyLightingVolumeShaders& opened, const TranslucencyVolumeMarkTextures& marks,
    int32 dim, bool dilate) noexcept {
    using ResultType = Result<TranslucencyVolumeMarkVoxelLists>;
    if (!opened.IsOpen() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        if (marks.marks[cascade].IsNull()) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }
    }

    const uint32 size = static_cast<uint32>(dim);
    const uint32 groups = GroupsFor(size, TranslucencyVolumeMarkGroupSize);
    TranslucencyVolumeMarkVoxelLists lists;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        lists.marks[cascade] = marks.marks[cascade];
    }

    // dilate(UE bSpatialFilter — 새 표지 clear 0 뒤 CS)다.
    if (dilate) {
        auto cleared = AddTranslucencyVolumeMarkClearPass(graph, cache, engineShaders, dim);
        if (!cleared) {
            return ResultType::Failure(cleared.Error());
        }

        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            auto* parameters = graph.AllocateParameters<TranslucencyVolumeMarkDilateParameters>();
            if (parameters == nullptr) {
                return ResultType::Failure(ErrorCode::OutOfMemory);
            }

            parameters->dilateSource.texture = marks.marks[cascade];
            parameters->dilateTarget.view = cleared.Value().writes[cascade];
            if (auto added = AddTranslucencyLightingVolumeDispatch(
                    graph, cache, shaders, opened.markDilateEntry, *opened.markDilateMap,
                    TranslucencyVolumeMarkDilateBindingNames(), parameters,
                    static_cast<const TranslucencyLightingVolumeProbeConstants*>(nullptr),
                    ComputeGroupCount{groups, groups, groups}, TranslucencyVolumeMarkDilatePassName,
                    "mark dilate");
                !added) {
                return ResultType::Failure(added.Error());
            }

            lists.marks[cascade] = cleared.Value().marks[cascade];
        }
    }

    const uint64 voxelCount = uint64{size} * size * size;
    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        graphics::BufferDesc listDesc;
        listDesc.size = (1u + voxelCount) * sizeof(uint32);
        listDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                         graphics::BufferUsage::Raw;
        auto list = graph.CreateBuffer(listDesc, "TranslucencyLightVolume.VoxelList");
        if (!list) {
            return ResultType::Failure(list.Error());
        }

        graphics::BufferViewDesc rawDesc;
        rawDesc.kind = graphics::BufferViewKind::Raw;
        rawDesc.access = graphics::ViewAccess::Read;
        auto listRead = graph.CreateBufferView(list.Value(), rawDesc);
        rawDesc.access = graphics::ViewAccess::ReadWrite;
        auto listWrite = graph.CreateBufferView(list.Value(), rawDesc);
        // clear는 개수 칸(원소 0)만 지운다(UE AddClearUAVPass(VoxelAllocator) — 목록 본문은
        // gather가 개수까지만 쓰고 소비도 개수까지만 읽는다).
        rawDesc.elementCount = 1;
        auto countWrite = graph.CreateBufferView(list.Value(), rawDesc);
        if (!listRead || !listWrite || !countWrite) {
            return ResultType::Failure(!listRead    ? listRead.Error()
                                       : !listWrite ? listWrite.Error()
                                                    : countWrite.Error());
        }

        graphics::BufferDesc argumentsDesc;
        argumentsDesc.size = TranslucencyVolumeMarkArgumentCount * sizeof(uint32);
        argumentsDesc.usage = graphics::BufferUsage::ShaderRead |
                              graphics::BufferUsage::ShaderWrite | graphics::BufferUsage::Indirect;
        auto arguments = graph.CreateBuffer(argumentsDesc, "TranslucencyLightVolume.IndirectArgs");
        if (!arguments) {
            return ResultType::Failure(arguments.Error());
        }

        graphics::BufferViewDesc argumentsViewDesc;
        argumentsViewDesc.format = graphics::PixelFormat::R32Uint;
        argumentsViewDesc.access = graphics::ViewAccess::ReadWrite;
        auto argumentsWrite = graph.CreateBufferView(arguments.Value(), argumentsViewDesc);
        if (!argumentsWrite) {
            return ResultType::Failure(argumentsWrite.Error());
        }

        if (auto cleared = AddTranslucencyVolumeMarkListClear(graph, countWrite.Value());
            !cleared) {
            return ResultType::Failure(cleared.Error());
        }

        auto* gather = graph.AllocateParameters<TranslucencyVolumeMarkGatherParameters>();
        auto* args = graph.AllocateParameters<TranslucencyVolumeMarkIndirectArgsParameters>();
        if (gather == nullptr || args == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        gather->gatherMarks.texture = lists.marks[cascade];
        gather->gatherVoxels.view = listWrite.Value();
        if (auto added = AddTranslucencyLightingVolumeDispatch(
                graph, cache, shaders, opened.markGatherEntry, *opened.markGatherMap,
                TranslucencyVolumeMarkGatherBindingNames(), gather,
                static_cast<const TranslucencyLightingVolumeProbeConstants*>(nullptr),
                ComputeGroupCount{groups, groups, groups}, TranslucencyVolumeMarkGatherPassName,
                "mark gather");
            !added) {
            return ResultType::Failure(added.Error());
        }

        args->argsVoxels.view = listRead.Value();
        args->argsTarget.view = argumentsWrite.Value();
        if (auto added = AddTranslucencyLightingVolumeDispatch(
                graph, cache, shaders, opened.markArgsEntry, *opened.markArgsMap,
                TranslucencyVolumeMarkArgsBindingNames(), args,
                static_cast<const TranslucencyLightingVolumeProbeConstants*>(nullptr),
                ComputeGroupCount{1, 1, 1}, TranslucencyVolumeMarkArgsPassName,
                "mark indirect arguments");
            !added) {
            return ResultType::Failure(added.Error());
        }

        lists.voxels[cascade] = listRead.Value();
        lists.voxelBuffers[cascade] = list.Value();
        lists.arguments[cascade] = arguments.Value();
    }

    return ResultType::Success(lists);
}

} // namespace rocks::render
