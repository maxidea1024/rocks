#include <Renderer/AmbientOcclusionGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/GroundTruthOcclusion.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 화면 AO pass다(Docs/Design/Renderer 30.4절 RS7c1).
namespace rocks::render {

namespace {

TraceScopeName AmbientOcclusionSetupPassName("Renderer.AmbientOcclusionSetup");
TraceScopeName AmbientOcclusionPassName("Renderer.AmbientOcclusion");
TraceScopeName GtaoCombinedPassName("Renderer.GtaoCombined");
TraceScopeName GtaoSpatialFilterPassName("Renderer.GtaoSpatialFilter");
TraceScopeName GtaoUpsamplePassName("Renderer.GtaoUpsample");
TraceScopeName GtaoTemporalFilterPassName("Renderer.GtaoTemporalFilter");
// CS 번호(AmbientOcclusionShaders 배열 순)다.
constexpr uint32 SetupIndex = 0;
constexpr uint32 PassIndex = 1;
constexpr uint32 GtaoCombinedIndex = 2;
constexpr uint32 GtaoSpatialFilterIndex = 3;
constexpr uint32 GtaoUpsampleIndex = 4;
constexpr uint32 GtaoTemporalFilterIndex = 5;
constexpr uint32 GtaoPassCount = AmbientOcclusionShaders::Count - GtaoCombinedIndex;
constexpr shader::ShaderTypeName AmbientOcclusionTypes[AmbientOcclusionShaders::Count] = {
    AmbientOcclusionSetupComputeType, AmbientOcclusionComputeType, GtaoCombinedComputeType,
    GtaoSpatialFilterComputeType,     GtaoUpsampleComputeType,     GtaoTemporalFilterComputeType};
constexpr const char* AmbientOcclusionTargets[AmbientOcclusionShaders::Count] = {
    AmbientOcclusionSetupTargetName, AmbientOcclusionTargetName, AmbientOcclusionTargetName,
    AmbientOcclusionTargetName,      AmbientOcclusionTargetName, AmbientOcclusionTargetName};
constexpr uint32 AmbientOcclusionConstantBytes[AmbientOcclusionShaders::Count] = {
    sizeof(AmbientOcclusionSetupConstants), sizeof(AmbientOcclusionPassConstants),
    sizeof(GroundTruthOcclusionConstants),  sizeof(GroundTruthOcclusionConstants),
    sizeof(GroundTruthOcclusionConstants),  sizeof(GtaoTemporalConstants)};
// 로그의 pass 이름이다(AmbientOcclusionShaders 배열 순).
constexpr const char* AmbientOcclusionPassLabels[AmbientOcclusionShaders::Count] = {
    "setup",         "step",
    "GTAO combined", "GTAO spatial filter",
    "GTAO upsample", "GTAO temporal filter"};

TraceScopeName& AmbientOcclusionTraceName(uint32 index) noexcept {
    switch (index) {
    case SetupIndex:
        return AmbientOcclusionSetupPassName;
    case GtaoCombinedIndex:
        return GtaoCombinedPassName;
    case GtaoSpatialFilterIndex:
        return GtaoSpatialFilterPassName;
    case GtaoUpsampleIndex:
        return GtaoUpsamplePassName;
    case GtaoTemporalFilterIndex:
        return GtaoTemporalFilterPassName;
    default:
        return AmbientOcclusionPassName;
    }
}

// pass 상수 flags.x bit 묶음이다(셰이더 AmbientOcclusion.rsf와 같다 — 30.4절 개정 121).
constexpr uint32 FlagQualityMask = 7u;
constexpr uint32 FlagSetupAsInput = 1u << 3;
constexpr uint32 FlagUpsample = 1u << 4;
constexpr uint32 FlagDepthBounds = 1u << 5;
constexpr uint32 FlagNormalFromDepth = 1u << 6;

graphics::PipelineBindingNames AmbientOcclusionBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = AmbientOcclusionTargets[index];
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct AmbientOcclusionRecord {
    explicit AmbientOcclusionRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const AmbientOcclusionParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    AmbientOcclusionSetupConstants setup{};
    AmbientOcclusionPassConstants pass{};
    GroundTruthOcclusionConstants gtao{};
    GtaoTemporalConstants temporal{};
    // CS 번호(SetupIndex 등)다.
    uint32 index = PassIndex;
    // 렌더러의 묶기 실패 수(AmbientOcclusionInputs::bindFailures)다.
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 렌더러마다 Error 한 번이고 그 pass는 아무것도 하지 않는다(그
// 프레임 AO 내용은 정의되지 않고, 렌더러는 다음 프레임부터 AO를 넣지 않는다 — 30.4절 개정 121).
void ExecuteAmbientOcclusion(GraphPassContext& pass,
                             const AmbientOcclusionRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    Result<void> set = Result<void>::Success();
    switch (record.index) {
    case SetupIndex:
        set = commands.SetDrawConstants(graphics::DrawConstantBytes(record.setup));
        break;
    case PassIndex:
        set = commands.SetDrawConstants(graphics::DrawConstantBytes(record.pass));
        break;
    case GtaoTemporalFilterIndex:
        set = commands.SetDrawConstants(graphics::DrawConstantBytes(record.temporal));
        break;
    default:
        set = commands.SetDrawConstants(graphics::DrawConstantBytes(record.gtao));
        break;
    }

    // 실패한 첫 부분(draw 상수 → 공유 상수 → 리소스)과 그 오류를 남긴다.
    const char* part = nullptr;
    ErrorCode error = ErrorCode::None;
    if (!set) {
        part = "draw constants";
        error = set.Error();
    } else if (auto shared = record.bindings.Apply(commands, record.slotMap); !shared) {
        part = "shared constants";
        error = shared.Error();
    } else if (auto resources = pass.SetParameters(*record.resourceMap, record.parameters);
               !resources) {
        part = "resources";
        error = resources.Error();
    }

    if (part != nullptr) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Pass} could not bind its {Part} ({Error}); "
                       "this frame's screen AO is undefined and later frames draw without "
                       "screen AO",
                       AmbientOcclusionPassLabels[record.index], part, ErrorCodeName(error));
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

// 같은 텍스처를 두 번 선언하지 않게 모은다.
struct ReadSet {
    GraphTexture textures[8];
    uint32 count = 0;

    void Add(GraphTexture texture) noexcept {
        if (texture.IsNull()) {
            return;
        }

        for (uint32 index = 0; index < count; ++index) {
            if (textures[index] == texture) {
                return;
            }
        }

        textures[count++] = texture;
    }
};

Result<graphics::PipelineHandle> AmbientOcclusionPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                          const AmbientOcclusionShaders& opened,
                                                          uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = AmbientOcclusionBindingNames(index);
    request.state.drawConstantBytes = AmbientOcclusionConstantBytes[index];
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer ambient occlusion {Pass} pipeline could not be created: {Error}",
                   AmbientOcclusionPassLabels[index], ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

Result<GraphTexture> CreateStorageTexture(RenderGraph& graph, IntVec2 extent,
                                          graphics::PixelFormat format, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// 최종 화면 AO다(AO decal stage가 색 대상으로 붙인다 — 30.5절 RS7d4).
Result<GraphTexture> CreateScreenTexture(RenderGraph& graph, IntVec2 extent,
                                         const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = RendererScreenAmbientOcclusionFormat;
    desc.usage = graphics::TextureUsage::Storage | graphics::TextureUsage::RenderTarget;
    return graph.CreateTexture(desc, name);
}

// pass 하나를 넣는다(reads는 읽기 텍스처, target은 쓰기 대상).
Result<void> AddAmbientOcclusionPass(RenderGraph& graph, const AmbientOcclusionShaders& opened,
                                     uint32 index, graphics::PipelineHandle pipeline,
                                     const ReadSet& reads, GraphTexture target,
                                     AmbientOcclusionParameters* parameters,
                                     const AmbientOcclusionRecord& base) noexcept {
    graphics::TextureViewDesc writeDesc;
    writeDesc.mipCount = 1;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(target, writeDesc);
    if (!write) {
        return Result<void>::Failure(write.Error());
    }

    if (index == SetupIndex) {
        parameters->setupTarget.view = write.Value();
    } else {
        parameters->aoTarget.view = write.Value();
    }

    GraphPassAccesses accesses(graph);
    for (uint32 read = 0; read < reads.count; ++read) {
        accesses.Texture(reads.textures[read], graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    AmbientOcclusionRecord record = base;
    record.slotMap = opened.slotMaps[index];
    record.resourceMap = opened.resources[index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline;
    auto added = graph.AddPass(
        AmbientOcclusionTraceName(index), GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteAmbientOcclusion(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

AmbientOcclusionSetupConstants
ToShader(const AmbientOcclusionSetupParameters& parameters) noexcept {
    AmbientOcclusionSetupConstants constants;
    constants.inputRect = {parameters.inputRectMin.x, parameters.inputRectMin.y,
                           parameters.inputRectSize.x, parameters.inputRectSize.y};
    constants.outputRect = {parameters.outputRectMin.x, parameters.outputRectMin.y,
                            parameters.outputRectSize.x, parameters.outputRectSize.y};
    constants.extents = {parameters.inputExtentInverse.x, parameters.inputExtentInverse.y,
                         parameters.thresholdInverse, 0.0f};
    constants.bufferUv = {parameters.bufferUvMax.x, parameters.bufferUvMax.y, parameters.ratio.x,
                          parameters.ratio.y};
    return constants;
}

AmbientOcclusionPassConstants ToShader(const AmbientOcclusionPassParameters& parameters) noexcept {
    AmbientOcclusionPassConstants constants;
    constants.params0 = {parameters.power, parameters.bias, parameters.intensity,
                         parameters.fadeMul};
    constants.params1 = {parameters.uvToRandom.x, parameters.uvToRandom.y, parameters.radius,
                         parameters.ratio};
    constants.params2 = {parameters.scaleToFullRes, parameters.depthFar,
                         parameters.scaleRadiusInWorldSpace, parameters.lerpFactor};
    constants.params3 = {parameters.temporalOffset.x, parameters.temporalOffset.y,
                         parameters.fadeAdd, parameters.invTanHalfFov};
    constants.hzbRemap = {parameters.hzbScale.x, parameters.hzbScale.y, parameters.hzbBias.x,
                          parameters.hzbBias.y};
    constants.rect = {parameters.rectMin.x, parameters.rectMin.y, parameters.rectSize.x,
                      parameters.rectSize.y};
    constants.downsampledRect = {parameters.downsampledMin.x, parameters.downsampledMin.y,
                                 parameters.downsampledMax.x, parameters.downsampledMax.y};
    const uint32 bits = (parameters.shaderQuality & FlagQualityMask) |
                        (parameters.setupAsInput ? FlagSetupAsInput : 0u) |
                        (parameters.upsample ? FlagUpsample : 0u) |
                        (parameters.depthBounds ? FlagDepthBounds : 0u) |
                        (parameters.normalFromDepth ? FlagNormalFromDepth : 0u);
    constants.flags = {bits, platform::BitCast<uint32>(parameters.extentInverse.x),
                       platform::BitCast<uint32>(parameters.extentInverse.y), 0u};
    return constants;
}

GroundTruthOcclusionConstants ToShader(const GtaoParameters& parameters) noexcept {
    GroundTruthOcclusionConstants constants;
    constants.rotation = {parameters.temporalCos, parameters.temporalSin, parameters.temporalOffset,
                          parameters.thickness};
    constants.angles = {parameters.angles, parameters.sinDeltaAngle, parameters.cosDeltaAngle,
                        parameters.falloffEnd};
    constants.screenToView = {parameters.screenToView.x, parameters.screenToView.y,
                              parameters.screenToView.z, parameters.screenToView.w};
    constants.fade = {parameters.fadeMul, parameters.fadeAdd, parameters.fadeDistance,
                      parameters.invTanHalfFov};
    constants.extentScale = {parameters.invBufferSize.x, parameters.invBufferSize.y,
                             parameters.hzbScale.x, parameters.hzbScale.y};
    constants.adjust = {parameters.power, parameters.intensity, parameters.bufferHeight, 0.0f};
    constants.rect = {parameters.rectMin.x, parameters.rectMin.y, parameters.rectSize.x,
                      parameters.rectSize.y};
    constants.flags = {parameters.shaderQuality, 0u, 0u, 0u};
    return constants;
}

GtaoTemporalConstants ToShader(const GtaoTemporalParameters& parameters) noexcept {
    GtaoTemporalConstants constants;
    for (int32 row = 0; row < 4; ++row) {
        for (int32 column = 0; column < 4; ++column) {
            constants.clipToPrevClip.m[row][column] = parameters.clipToPrevClip[row][column];
        }
    }

    constants.rect = {parameters.rectMin.x, parameters.rectMin.y, parameters.rectSize.x,
                      parameters.rectSize.y};
    constants.prevScaleBias = {parameters.prevScaleBias.x, parameters.prevScaleBias.y,
                               parameters.prevScaleBias.z, parameters.prevScaleBias.w};
    constants.extents = {parameters.invBufferSize.x, parameters.invBufferSize.y,
                         static_cast<float>(parameters.historySize.x),
                         static_cast<float>(parameters.historySize.y)};
    constants.control = {parameters.velocityMissing ? GtaoTemporalFlagNoVelocity : 0u,
                         platform::BitCast<uint32>(parameters.blendWeight), 0u, 0u};
    return constants;
}

// step·final의 dispatch 그룹이다(절대 짝수 좌표에 맞춘 사각형을 덮는다 — quad blur).
ComputeGroupCount PassGroups(const AmbientOcclusionPassParameters& parameters) noexcept {
    const int32 minX = parameters.rectMin.x & ~1;
    const int32 minY = parameters.rectMin.y & ~1;
    const int32 maxX = (parameters.rectMin.x + parameters.rectSize.x + 1) & ~1;
    const int32 maxY = (parameters.rectMin.y + parameters.rectSize.y + 1) & ~1;
    return GroupCountFor(static_cast<uint32>(maxX - minX), static_cast<uint32>(maxY - minY),
                         AmbientOcclusionGroupSide, AmbientOcclusionGroupSide);
}

// GTAO pass 사슬이다(UE AddPostProcessingGTAOAllPasses — Combined → 공간 필터 → 시간 필터 →
// upsample, 30.4절 RS7c3a·RS7c3b). 넷 다 장면 extent RGBA8Unorm에 사각형만 쓴다.
Result<AmbientOcclusionOutputs> AddGtaoPasses(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders,
                                              const AmbientOcclusionShaders& opened,
                                              const AmbientOcclusionInputs& inputs) noexcept {
    graphics::PipelineHandle pipelines[GtaoPassCount];
    for (uint32 stage = 0; stage < GtaoPassCount; ++stage) {
        auto pipeline = AmbientOcclusionPipeline(cache, shaders, opened, GtaoCombinedIndex + stage);
        if (!pipeline) {
            return Result<AmbientOcclusionOutputs>::Failure(pipeline.Error());
        }

        pipelines[stage] = pipeline.Value();
    }

    const AmbientOcclusionPlan& plan = inputs.plan;
    const GtaoParameters values = ComputeGtaoParameters(
        *inputs.post, inputs.view, plan.config.shaderQuality, plan.scene.extent, inputs.frameIndex);
    const GroundTruthOcclusionConstants constants = ToShader(values);
    // 이력이 없으면 흰 1×1과 그 viewport다(UE WhiteDummy).
    const bool hasHistory = !inputs.gtaoHistory.IsNull();
    const GtaoTemporalParameters temporalValues =
        ComputeGtaoTemporalParameters(values, inputs.clipToPrevClip, inputs.velocity.IsNull(),
                                      hasHistory ? inputs.gtaoHistoryExtent : IntVec2(1, 1),
                                      hasHistory ? inputs.gtaoHistoryRectMin : IntVec2(0, 0),
                                      hasHistory ? inputs.gtaoHistoryRectSize : IntVec2(1, 1));
    const GtaoTemporalConstants temporalConstants = ToShader(temporalValues);
    const GraphTexture historyBound = hasHistory ? inputs.gtaoHistory : inputs.white;
    const GraphTexture velocityBound = inputs.velocity.IsNull() ? inputs.white : inputs.velocity;
    const uint32 width = static_cast<uint32>(values.rectSize.x);
    const uint32 height = static_cast<uint32>(values.rectSize.y);
    // pass 하나다(input은 앞 AO — Combined는 비워 흰 자리를 묶는다).
    const auto addGtao = [&](uint32 index, GraphTexture input, ComputeGroupCount groups,
                             const char* name) noexcept -> Result<GraphTexture> {
        auto texture = index == GtaoUpsampleIndex
                           ? CreateScreenTexture(graph, plan.scene.extent, name)
                           : CreateStorageTexture(graph, plan.scene.extent,
                                                  graphics::PixelFormat::RGBA8Unorm, name);
        AmbientOcclusionParameters* parameters =
            graph.AllocateParameters<AmbientOcclusionParameters>();
        if (!texture || parameters == nullptr) {
            return Result<GraphTexture>::Failure(!texture ? texture.Error()
                                                          : ErrorCode::OutOfMemory);
        }

        const GraphTexture inputBound = input.IsNull() ? inputs.white : input;
        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferA.texture = inputs.white;
        parameters->hzb.texture = inputs.hzbFurthest;
        parameters->setupInput.texture = inputs.white;
        parameters->normalsInput.texture = inputs.white;
        parameters->downsampledAo.texture = inputBound;
        parameters->randomNormals.texture = inputs.randomNormals;
        parameters->sceneVelocity.texture = velocityBound;
        parameters->history.texture = historyBound;
        ReadSet reads;
        reads.Add(inputs.depth);
        reads.Add(inputs.white);
        reads.Add(inputs.hzbFurthest);
        reads.Add(inputBound);
        reads.Add(inputs.randomNormals);
        reads.Add(velocityBound);
        reads.Add(historyBound);
        AmbientOcclusionRecord record(*inputs.bindings);
        record.failures = inputs.bindFailures;
        record.index = index;
        record.gtao = constants;
        record.temporal = temporalConstants;
        record.groups = groups;
        if (auto added =
                AddAmbientOcclusionPass(graph, opened, index, pipelines[index - GtaoCombinedIndex],
                                        reads, texture.Value(), parameters, record);
            !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }

        return texture;
    };

    AmbientOcclusionOutputs outputs;
    auto combined =
        addGtao(GtaoCombinedIndex, GraphTexture{},
                GroupCountFor(width, height, GtaoGroupSide, GtaoGroupSide), "GtaoCombined");
    if (!combined) {
        return Result<AmbientOcclusionOutputs>::Failure(combined.Error());
    }

    auto filtered =
        addGtao(GtaoSpatialFilterIndex, combined.Value(),
                GroupCountFor(width, height, GtaoFilterGroupWidth, GtaoFilterGroupHeight),
                "GtaoSpatialFilter");
    if (!filtered) {
        return Result<AmbientOcclusionOutputs>::Failure(filtered.Error());
    }

    auto temporal =
        addGtao(GtaoTemporalFilterIndex, filtered.Value(),
                GroupCountFor(width, height, GtaoGroupSide, GtaoGroupSide), "GtaoTemporalFilter");
    if (!temporal) {
        return Result<AmbientOcclusionOutputs>::Failure(temporal.Error());
    }

    auto screen = addGtao(GtaoUpsampleIndex, temporal.Value(),
                          GroupCountFor(width, height, GtaoGroupSide, GtaoGroupSide),
                          "ScreenAmbientOcclusion");
    if (!screen) {
        return Result<AmbientOcclusionOutputs>::Failure(screen.Error());
    }

    outputs.gtaoCombined = combined.Value();
    outputs.gtaoFiltered = filtered.Value();
    outputs.gtaoTemporal = temporal.Value();
    outputs.screen = screen.Value();
    return Result<AmbientOcclusionOutputs>::Success(outputs);
}

} // namespace

Result<void> OpenAmbientOcclusion(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  AmbientOcclusionShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < AmbientOcclusionShaders::Count; ++index) {
        auto entry =
            shaders.FindEntry(AmbientOcclusionTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            // 첫 CS부터 없으면 Deferred를 쿠킹하지 않은 집합이다(Deferred 조명과 같이 알린다).
            if (index == SetupIndex && entry.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            Log::Error(LogRenderer,
                       "Renderer ambient occlusion needs {Type} in the engine shader set (recook "
                       "the engine shaders): {Error}",
                       AmbientOcclusionTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Type} shared constant map failed: {Reason}",
                       AmbientOcclusionTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<AmbientOcclusionParameters>(), stages,
            AmbientOcclusionBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer ambient occlusion {Type} resource map failed: {Reason}",
                       AmbientOcclusionTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(resourceMap.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(resourceMap.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        out.entries[index] = entry.Value();
        out.slotMaps[index] = slotMap.Value();
        out.resources[index] = Move(owned.Value());
    }

    return Result<void>::Success();
}

Result<GraphTexture> CreateAmbientOcclusionRandomTexture(RenderGraph& graph,
                                                         Span<const uint8> data) noexcept {
    constexpr usize Bytes = static_cast<usize>(AmbientOcclusionRandomSize) *
                            AmbientOcclusionRandomSize * AmbientOcclusionRandomTexelBytes;
    if (data.Size() < Bytes) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(AmbientOcclusionRandomSize);
    desc.height = static_cast<uint32>(AmbientOcclusionRandomSize);
    desc.format = graphics::PixelFormat::RG8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "AmbientOcclusionRandom");
    if (!texture) {
        return texture;
    }

    if (auto uploaded =
            graph.UploadTexture(texture.Value(), 0, Span<const uint8>(data.Data(), Bytes));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<GraphTexture> CreateAmbientOcclusionWhiteTexture(RenderGraph& graph) noexcept {
    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "AmbientOcclusionWhite");
    if (!texture) {
        return texture;
    }

    const uint8 white[4] = {255, 255, 255, 255};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(white, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

Result<AmbientOcclusionOutputs>
AddAmbientOcclusionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const AmbientOcclusionShaders& opened,
                          const AmbientOcclusionInputs& inputs) noexcept {
    const AmbientOcclusionPlan& plan = inputs.plan;
    // 깊이 재구성 법선(Forward+)은 1 level final만이고 GBuffer A가 없어도 된다(30.4절 RS7c2).
    // GTAO는 깊이 법선이라 GBuffer A를 읽지 않는다(RS7c3).
    const bool normalsInvalid = plan.gtao ? false
                                : plan.normalFromDepth
                                    ? plan.config.levels != AmbientOcclusionForwardMaxLevels
                                    : inputs.gbufferA.IsNull();
    if (inputs.bindings == nullptr || inputs.post == nullptr || inputs.bindFailures == nullptr ||
        plan.config.levels <= 0 || plan.config.levels > AmbientOcclusionMaxLevels ||
        inputs.white.IsNull() || inputs.randomNormals.IsNull() || inputs.depth.IsNull() ||
        inputs.hzbFurthest.IsNull() || normalsInvalid) {
        Log::Error(LogRenderer, "Renderer ambient occlusion inputs are invalid (bindings, post "
                                "settings, failure counter, plan levels, depth, HZB, GBuffer A or "
                                "fallback textures); no AO is drawn");
        return Result<AmbientOcclusionOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    if (plan.gtao) {
        return AddGtaoPasses(graph, cache, shaders, opened, inputs);
    }

    auto setupPipeline = AmbientOcclusionPipeline(cache, shaders, opened, SetupIndex);
    auto passPipeline = AmbientOcclusionPipeline(cache, shaders, opened, PassIndex);
    if (!setupPipeline || !passPipeline) {
        return Result<AmbientOcclusionOutputs>::Failure(!setupPipeline ? setupPipeline.Error()
                                                                       : passPipeline.Error());
    }

    const PostSettings& post = *inputs.post;
    const uint32 quality = plan.config.shaderQuality;
    AmbientOcclusionOutputs outputs;
    const auto addSetup = [&](uint32 level,
                              const AmbientOcclusionViewport& input) noexcept -> Result<void> {
        const AmbientOcclusionViewport& output = plan.setup[level];
        auto texture =
            CreateStorageTexture(graph, output.extent, graphics::PixelFormat::RGBA16Float,
                                 level == 0 ? "AmbientOcclusionSetup1" : "AmbientOcclusionSetup2");
        AmbientOcclusionParameters* parameters =
            graph.AllocateParameters<AmbientOcclusionParameters>();
        if (!texture || parameters == nullptr) {
            return Result<void>::Failure(!texture ? texture.Error() : ErrorCode::OutOfMemory);
        }

        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferA.texture = inputs.gbufferA;
        ReadSet reads;
        reads.Add(inputs.depth);
        reads.Add(inputs.gbufferA);
        AmbientOcclusionRecord record(*inputs.bindings);
        record.failures = inputs.bindFailures;
        record.index = SetupIndex;
        const AmbientOcclusionSetupParameters values =
            ComputeAmbientOcclusionSetupParameters(post, input, output, plan.scene);
        record.setup = ToShader(values);
        record.groups = GroupCountFor(static_cast<uint32>(values.outputRectSize.x),
                                      static_cast<uint32>(values.outputRectSize.y),
                                      AmbientOcclusionGroupSide, AmbientOcclusionGroupSide);
        if (auto added = AddAmbientOcclusionPass(graph, opened, SetupIndex, setupPipeline.Value(),
                                                 reads, texture.Value(), parameters, record);
            !added) {
            return added;
        }

        outputs.setup[level] = texture.Value();
        return Result<void>::Success();
    };
    // step·final 하나다. setupInput·normals·downsampled가 null이면 흰 텍스처를 묶는다(셰이더는
    // flags로 읽지 않는다).
    const auto addPass = [&](const AmbientOcclusionViewport& viewport, GraphTexture setupInput,
                             GraphTexture normals, GraphTexture downsampled,
                             const AmbientOcclusionViewport* downsampledViewport, bool setupAsInput,
                             bool screenOutput, const char* name) noexcept -> Result<GraphTexture> {
        // final(screenOutput)은 화면 AO다 — AO decal 대상이라 RenderTarget도 된다(30.5절 RS7d4,
        // 개정 148: 주소 비교 대신 명시 인자). step은 setup viewport의 Storage다.
        auto texture = screenOutput ? CreateScreenTexture(graph, viewport.extent, name)
                                    : CreateStorageTexture(graph, viewport.extent,
                                                           graphics::PixelFormat::RGBA8Unorm, name);
        AmbientOcclusionParameters* parameters =
            graph.AllocateParameters<AmbientOcclusionParameters>();
        if (!texture || parameters == nullptr) {
            return Result<GraphTexture>::Failure(!texture ? texture.Error()
                                                          : ErrorCode::OutOfMemory);
        }

        const GraphTexture setupBound = setupInput.IsNull() ? inputs.white : setupInput;
        const GraphTexture normalsBound = normals.IsNull() ? inputs.white : normals;
        const GraphTexture downsampledBound = downsampled.IsNull() ? inputs.white : downsampled;
        // 깊이 재구성 법선이면 GBuffer A를 읽지 않는다(흰 자리).
        const GraphTexture gbufferBound = inputs.gbufferA.IsNull() ? inputs.white : inputs.gbufferA;
        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferA.texture = gbufferBound;
        parameters->hzb.texture = inputs.hzbFurthest;
        parameters->setupInput.texture = setupBound;
        parameters->normalsInput.texture = normalsBound;
        parameters->downsampledAo.texture = downsampledBound;
        parameters->randomNormals.texture = inputs.randomNormals;
        ReadSet reads;
        reads.Add(inputs.depth);
        reads.Add(gbufferBound);
        reads.Add(inputs.hzbFurthest);
        reads.Add(setupBound);
        reads.Add(normalsBound);
        reads.Add(downsampledBound);
        reads.Add(inputs.randomNormals);
        AmbientOcclusionRecord record(*inputs.bindings);
        record.failures = inputs.bindFailures;
        const AmbientOcclusionPassParameters values = ComputeAmbientOcclusionPassParameters(
            post, inputs.view, quality, viewport, plan.scene, downsampledViewport, setupAsInput,
            !setupAsInput && plan.depthBounds, !setupAsInput && plan.normalFromDepth);
        record.pass = ToShader(values);
        record.groups = PassGroups(values);
        if (auto added = AddAmbientOcclusionPass(graph, opened, PassIndex, passPipeline.Value(),
                                                 reads, texture.Value(), parameters, record);
            !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }

        return texture;
    };

    if (plan.config.levels >= 2) {
        if (auto added = addSetup(0, plan.scene); !added) {
            return Result<AmbientOcclusionOutputs>::Failure(added.Error());
        }

        if (plan.config.levels >= 3) {
            if (auto added = addSetup(1, plan.setup[0]); !added) {
                return Result<AmbientOcclusionOutputs>::Failure(added.Error());
            }

            auto step = addPass(plan.setup[1], outputs.setup[1], outputs.setup[1], GraphTexture{},
                                nullptr, true, false, "AmbientOcclusionStep2");
            if (!step) {
                return Result<AmbientOcclusionOutputs>::Failure(step.Error());
            }

            outputs.step[1] = step.Value();
        }

        auto step = addPass(plan.setup[0], outputs.setup[0], outputs.setup[0], outputs.step[1],
                            plan.config.levels >= 3 ? &plan.setup[1] : nullptr, true, false,
                            "AmbientOcclusionStep1");
        if (!step) {
            return Result<AmbientOcclusionOutputs>::Failure(step.Error());
        }

        outputs.step[0] = step.Value();
    }

    auto final = addPass(plan.scene, GraphTexture{}, outputs.setup[0], outputs.step[0],
                         plan.config.levels >= 2 ? &plan.setup[0] : nullptr, false, true,
                         "ScreenAmbientOcclusion");
    if (!final) {
        return Result<AmbientOcclusionOutputs>::Failure(final.Error());
    }

    outputs.screen = final.Value();
    return Result<AmbientOcclusionOutputs>::Success(outputs);
}

} // namespace rocks::render
