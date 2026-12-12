#include <Renderer/SubsurfaceSeparableGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Renderer/SubsurfaceBurley.h>
#include <Shared/SubsurfaceBurleyLayout.h>
#include <Shared/SubsurfaceSeparableLayout.h>
#include <Shared/SubsurfaceTileLayout.h>

// 화면 공간 산란 setup·분리형 합성곱 pass다(Docs/Design/Renderer 32.8.4절 RS9b3b).
namespace rocks::render {

namespace {

TraceScopeName SubsurfaceClearPassName("Renderer.SubsurfaceClear");
TraceScopeName SubsurfaceSetupPassName("Renderer.SubsurfaceSetup");
TraceScopeName SubsurfacePassthroughPassName("Renderer.SubsurfaceSetupPassthrough");
TraceScopeName SubsurfaceHorizontalPassName("Renderer.SubsurfaceSeparableHorizontal");
TraceScopeName SubsurfaceVerticalPassName("Renderer.SubsurfaceSeparableVertical");
TraceScopeName SubsurfaceBurleySetupPassName("Renderer.SubsurfaceBurleySetup");
TraceScopeName SubsurfaceBurleyPassthroughPassName("Renderer.SubsurfaceBurleySetupPassthrough");

// CS 번호(SubsurfaceSeparableShaders 배열 순)다.
constexpr uint32 SubsurfaceSetupCsIndex = 0;
constexpr uint32 SubsurfaceSeparableCsIndex = 1;
constexpr uint32 SubsurfaceBurleySetupCsIndex = 2;
static_assert(SubsurfaceBurleySetupCsIndex + 1 == SubsurfaceSeparableShaders::Count,
              "the Burley setup CS is the last subsurface scattering CS");
constexpr shader::ShaderTypeName SubsurfaceSeparableTypes[SubsurfaceSeparableShaders::Count] = {
    SubsurfaceSetupComputeType, SubsurfaceSeparableComputeType, SubsurfaceBurleySetupComputeType};

// 자원 이름(SubsurfaceSeparableParameters 멤버 — HLSL 이름)이다.
constexpr char TileListName[] = "tileList";
constexpr char TargetName[] = "subsurfaceTarget";
constexpr char TileTypeFlagsName[] = "tileTypeFlags";
constexpr char ProfileIdTargetName[] = "burleyProfileIdTarget";
// 결과 텍스처 형식이다(UE PF_FloatRGBA).
constexpr graphics::PixelFormat SubsurfaceTextureFormat = graphics::PixelFormat::RGBA16Float;

graphics::PipelineBindingNames SubsurfaceSeparableBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = TileListName;
    names.writableTextures[0] = TargetName;
    names.writableTextures[1] = ProfileIdTargetName;
    // 쓰기 텍스처와 쓰기 버퍼는 같은 쓰기 slot 번호를 나눠 쓴다(slot 0·1은 텍스처).
    names.writableBuffers[2] = TileTypeFlagsName;
    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct SubsurfaceSeparableRecord {
    explicit SubsurfaceSeparableRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SubsurfaceSeparableParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    GraphBuffer dispatch;
    uint64 dispatchOffset = 0;
    SubsurfaceSeparableConstants constants{};
    const char* label = "";
    uint32* failures = nullptr;
};

// 묶고 간접 dispatch한다. 묶기 실패는 렌더러마다 Error 한 번이고 그 pass는 아무것도 하지
// 않는다(지운 0이 남는다).
void ExecuteSubsurfaceSeparable(GraphPassContext& pass,
                                const SubsurfaceSeparableRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const bool constants =
        commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) && constants;
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer subsurface {Pass} could not bind its constants or resources; "
                       "this frame's subsurface scattering stays cleared",
                       record.label);
        }

        return;
    }

    commands.DispatchIndirect(pass.Buffer(record.dispatch), record.dispatchOffset);
}

Result<graphics::PipelineHandle>
SubsurfaceSeparablePipeline(PipelineCache& cache, ShaderSet& shaders,
                            const SubsurfaceSeparableShaders& opened, uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = SubsurfaceSeparableBindingNames();
    request.state.drawConstantBytes = sizeof(SubsurfaceSeparableConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer subsurface {Type} pipeline could not be created: {Error}",
                   SubsurfaceSeparableTypes[index].name, ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

Result<GraphTexture> CreateSubsurfaceTexture(RenderGraph& graph, IntVec2 extent, const char* name,
                                             uint32 mipLevels = 1) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.mipLevels = mipLevels;
    desc.format = SubsurfaceTextureFormat;
    // 지우기는 load clear(raster)이고, CS가 쓰고, 분리형이 샘플러로 읽는다(Storage 그래프 텍스처는
    // 읽기 view로도 묶인다 — Sampled는 업로드 전용 그래프 용도다).
    desc.usage = graphics::TextureUsage::Storage | graphics::TextureUsage::RenderTarget;
    return graph.CreateTexture(desc, name);
}

// 분리형 입력 샘플러다(UE GetSamplerState — r.SSS.Filter 1 bilinear·0 point, AM_Border).
graphics::SamplerDesc SubsurfaceInputSampler(bool bilinear) noexcept {
    graphics::SamplerDesc sampler;
    sampler.filter = bilinear ? graphics::Filter::Bilinear : graphics::Filter::Point;
    sampler.addressU = graphics::AddressMode::Border;
    sampler.addressV = graphics::AddressMode::Border;
    sampler.addressW = graphics::AddressMode::Border;
    sampler.borderColor = graphics::BorderColor::TransparentBlack;
    return sampler;
}

// 한 pass의 정의다.
struct SubsurfaceSeparableStep {
    TraceScopeName* name = nullptr;
    const char* label = "";
    uint32 index = SubsurfaceSetupCsIndex;
    uint32 listKind = SubsurfaceTileTypeAllNonPassthrough;
    uint32 flags = 0;
    GraphTexture input;
    GraphTexture target;
};

// 공통 상수(viewport·extent·장면 범위·분리형 입력 범위)다.
SubsurfaceSeparableConstants
SubsurfaceSeparableBaseConstants(const SubsurfaceSeparableInputs& inputs) noexcept {
    const SubsurfaceViewport& viewport = inputs.tiles.viewport;
    SubsurfaceSeparableConstants base{};
    base.outputRect = {viewport.rectMin.x, viewport.rectMin.y,
                       viewport.rectMin.x + viewport.rectSize.x,
                       viewport.rectMin.y + viewport.rectSize.y};
    base.outputExtents = {
        1.0f / static_cast<float>(viewport.extent.x), 1.0f / static_cast<float>(viewport.extent.y),
        static_cast<float>(viewport.extent.x), static_cast<float>(viewport.extent.y)};
    const float sceneInverseX = 1.0f / static_cast<float>(inputs.sceneExtent.x);
    const float sceneInverseY = 1.0f / static_cast<float>(inputs.sceneExtent.y);
    base.sceneExtents = {
        sceneInverseX, sceneInverseY,
        (static_cast<float>(inputs.viewRectMin.x + inputs.renderSize.x) - 0.5f) * sceneInverseX,
        (static_cast<float>(inputs.viewRectMin.y + inputs.renderSize.y) - 0.5f) * sceneInverseY};
    const Vec4d bilinearRange = SubsurfaceInputBilinearRange(viewport);
    base.inputBilinear = {static_cast<float>(bilinearRange.x), static_cast<float>(bilinearRange.y),
                          static_cast<float>(bilinearRange.z), static_cast<float>(bilinearRange.w)};
    return base;
}

bool SubsurfaceSeparableInputsValid(const SubsurfaceSeparableShaders& opened,
                                    const SubsurfaceSeparableInputs& inputs) noexcept {
    return opened.entries[SubsurfaceSetupCsIndex] != NoShaderSetEntry &&
           inputs.bindings != nullptr && inputs.bindFailures != nullptr &&
           !inputs.sceneColor.IsNull() && !inputs.depth.IsNull() && !inputs.gbufferB.IsNull() &&
           !inputs.gbufferD.IsNull() && !inputs.subsurfaceProfileAtlas.IsNull() &&
           !inputs.tiles.lists.IsNull() && !inputs.tiles.dispatch.IsNull();
}

} // namespace

Result<void> OpenSubsurfaceSeparable(Allocator& allocator, ShaderSet& shaders,
                                     const SharedConstantSlotTable& slots,
                                     SubsurfaceSeparableShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < SubsurfaceSeparableShaders::Count; ++index) {
        auto entry =
            shaders.FindEntry(SubsurfaceSeparableTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            // 첫 CS부터 없으면 Deferred를 쿠킹하지 않은 집합이다(Deferred 조명과 같이 알린다).
            if (index == SubsurfaceSetupCsIndex && entry.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            Log::Error(LogRenderer,
                       "Renderer subsurface scattering needs {Type} in the engine shader set "
                       "(recook the engine shaders): {Error}",
                       SubsurfaceSeparableTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(
                LogRenderer, "Renderer subsurface {Type} shared constant map failed: {Reason}",
                SubsurfaceSeparableTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<SubsurfaceSeparableParameters>(), stages,
            SubsurfaceSeparableBindingNames(), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer, "Renderer subsurface {Type} resource map failed: {Reason}",
                       SubsurfaceSeparableTypes[index].name,
                       reason != nullptr ? reason : "no reason");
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

namespace {

// 한 pass를 넣는다(setup·Burley setup·분리형 공통).
Result<void> AddSubsurfaceSeparableStep(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SubsurfaceSeparableShaders& opened, const SubsurfaceSeparableInputs& inputs,
    const SubsurfaceSeparableConstants& base, GraphBufferView listRead,
    const SubsurfaceSeparableStep& step, const SubsurfaceSeparableOutputs& outputs,
    const SubsurfaceBurleySetupInputs* burley) noexcept {
    const SubsurfaceViewport& viewport = inputs.tiles.viewport;
    const IntVec2 tileDimension = inputs.tiles.tileDimension;
    const uint32 tileCount =
        static_cast<uint32>(tileDimension.x) * static_cast<uint32>(tileDimension.y);
    auto pipeline = SubsurfaceSeparablePipeline(cache, shaders, opened, step.index);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.mipCount = 1;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(step.target, writeDesc);
    SubsurfaceSeparableParameters* parameters =
        graph.AllocateParameters<SubsurfaceSeparableParameters>();
    if (!write || parameters == nullptr) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->tileList.view = listRead;
    parameters->subsurfaceTarget.view = write.Value();
    SubsurfaceSeparableRecord record(*inputs.bindings);
    record.slotMap = opened.slotMaps[step.index];
    record.resourceMap = opened.resources[step.index].Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.dispatch = inputs.tiles.dispatch;
    record.dispatchOffset =
        static_cast<uint64>(step.listKind) * SubsurfaceTileDispatchUints * sizeof(uint32);
    record.label = step.label;
    record.failures = inputs.bindFailures;
    record.constants = base;
    const SubsurfaceKernelRange kernel = SubsurfaceKernelForSampleSet(inputs.sampleSet);
    record.constants.controls = {step.listKind * tileCount, step.flags, kernel.column,
                                 kernel.count};
    GraphPassAccesses accesses(graph);
    accesses.BufferView(listRead, graphics::ResourceAccess::SrvCompute)
        .Buffer(inputs.tiles.dispatch, graphics::ResourceAccess::IndirectArgs)
        .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvCompute);
    if (step.index != SubsurfaceSeparableCsIndex) {
        parameters->sceneColorInput.texture = inputs.sceneColor;
        parameters->sceneDepth.texture = inputs.depth;
        parameters->gbufferB.texture = inputs.gbufferB;
        accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.depth, graphics::ResourceAccess::SrvCompute);
    }

    if (step.index == SubsurfaceBurleySetupCsIndex) {
        // Burley setup: 종류 분류·cache다. controls.z는 타일 차원 x, inputBilinear는 장면 view
        // 사각형 bilinear 범위(UE GetSubsurfaceProfileId의 장면 색 범위)다.
        const float sceneInverseX = 1.0f / static_cast<float>(inputs.sceneExtent.x);
        const float sceneInverseY = 1.0f / static_cast<float>(inputs.sceneExtent.y);
        record.constants.inputBilinear = {
            (static_cast<float>(inputs.viewRectMin.x) + 0.5f) * sceneInverseX,
            (static_cast<float>(inputs.viewRectMin.y) + 0.5f) * sceneInverseY,
            (static_cast<float>(inputs.viewRectMin.x + inputs.renderSize.x) - 0.5f) * sceneInverseX,
            (static_cast<float>(inputs.viewRectMin.y + inputs.renderSize.y) - 0.5f) *
                sceneInverseY};
        record.constants.controls.z = static_cast<uint32>(tileDimension.x);
        graphics::BufferViewDesc flagsDesc;
        flagsDesc.format = graphics::PixelFormat::R32Uint;
        flagsDesc.access = graphics::ViewAccess::ReadWrite;
        auto flagsWrite = graph.CreateBufferView(outputs.tileTypeFlags, flagsDesc);
        graphics::TextureViewDesc idDesc;
        idDesc.mipCount = 1;
        idDesc.access = graphics::ViewAccess::ReadWrite;
        auto idWrite = graph.CreateTextureView(burley->profileIds, idDesc);
        if (!flagsWrite || !idWrite) {
            return Result<void>::Failure(!flagsWrite ? flagsWrite.Error() : idWrite.Error());
        }

        parameters->tileTypeFlags.view = flagsWrite.Value();
        parameters->burleyProfileIdTarget.view = idWrite.Value();
        parameters->gbufferD.texture = inputs.gbufferD;
        parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
        accesses.BufferView(flagsWrite.Value(), graphics::ResourceAccess::UavCompute)
            .TextureView(idWrite.Value(), graphics::ResourceAccess::UavCompute)
            .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvCompute);
    } else if (step.index == SubsurfaceSeparableCsIndex) {
        const bool vertical = (step.flags & SubsurfaceSeparableFlagVertical) != 0;
        const Vec2d direction = SubsurfaceSeparableDirection(viewport, vertical);
        record.constants.kernelStep = {
            static_cast<float>(direction.x), static_cast<float>(direction.y),
            static_cast<float>(inputs.sssScaleX), static_cast<float>(inputs.sssScaleZ)};
        parameters->subsurfaceInput.texture = step.input;
        parameters->subsurfaceInput.sampler =
            SamplerOverride::Of(SubsurfaceInputSampler(inputs.bilinearFilter));
        parameters->gbufferB.texture = inputs.gbufferB;
        parameters->gbufferD.texture = inputs.gbufferD;
        parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
        accesses.Texture(step.input, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.gbufferD, graphics::ResourceAccess::SrvCompute)
            .Texture(inputs.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvCompute);
    }

    accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
    // 재합성(32.8.5절 RS9b3c)이 SubpassTwo를 읽어 사슬을 남긴다(side effect 아님).
    auto added = graph.AddPass(
        *step.name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteSubsurfaceSeparable(pass, record); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

Result<GraphBufferView> SubsurfaceListRead(RenderGraph& graph,
                                           const SubsurfaceSeparableInputs& inputs) noexcept {
    graphics::BufferViewDesc listDesc;
    listDesc.format = graphics::PixelFormat::R32Uint;
    listDesc.access = graphics::ViewAccess::Read;
    return graph.CreateBufferView(inputs.tiles.lists, listDesc);
}

} // namespace

Result<SubsurfaceSeparableOutputs>
AddSubsurfaceSetupPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                         const SubsurfaceSeparableShaders& opened,
                         const SubsurfaceSeparableInputs& inputs,
                         const SubsurfaceBurleySetupInputs* burley) noexcept {
    if (!SubsurfaceSeparableInputsValid(opened, inputs) ||
        (burley != nullptr && (opened.entries[SubsurfaceBurleySetupCsIndex] == NoShaderSetEntry ||
                               burley->profileIds.IsNull() || burley->setupMipCount == 0))) {
        return Result<SubsurfaceSeparableOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const SubsurfaceViewport& viewport = inputs.tiles.viewport;
    SubsurfaceSeparableOutputs outputs;
    auto setup = CreateSubsurfaceTexture(graph, viewport.extent, "SubsurfaceSetup",
                                         burley != nullptr ? burley->setupMipCount : 1u);
    auto one = CreateSubsurfaceTexture(graph, viewport.extent, "SubsurfaceSubpassOne");
    auto two = CreateSubsurfaceTexture(graph, viewport.extent, "SubsurfaceSubpassTwo");
    if (!setup || !one || !two) {
        return Result<SubsurfaceSeparableOutputs>::Failure(!setup ? setup.Error()
                                                           : !one ? one.Error()
                                                                  : two.Error());
    }

    outputs.setup = setup.Value();
    outputs.subpassOne = one.Value();
    outputs.subpassTwo = two.Value();
    const IntVec2 tileDimension = inputs.tiles.tileDimension;
    if (burley != nullptr) {
        graphics::BufferDesc flagsDesc;
        flagsDesc.size = static_cast<uint64>(tileDimension.x) *
                         static_cast<uint64>(tileDimension.y) * sizeof(uint32);
        if (flagsDesc.size == 0) {
            flagsDesc.size = sizeof(uint32);
        }

        flagsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
        auto flags = graph.CreateBuffer(flagsDesc, "SubsurfaceTileTypeFlags");
        if (!flags) {
            return Result<SubsurfaceSeparableOutputs>::Failure(flags.Error());
        }

        outputs.tileTypeFlags = flags.Value();
    }

    // 셋 다 늘 0으로 지운다(32.8.4절 — 타일 밖을 읽는 이웃 표본이 0을 보고, 개수 0이면 아무도 읽지
    // 않는다). 그리기 없는 raster pass의 load clear다(UE AddClearUAVPass — Setup은 mip 0만).
    {
        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(outputs.setup, GraphLoadAction::Clear, {0, 0, 0, 0})
            .RenderTarget(outputs.subpassOne, GraphLoadAction::Clear, {0, 0, 0, 0})
            .RenderTarget(outputs.subpassTwo, GraphLoadAction::Clear, {0, 0, 0, 0});
        auto cleared =
            graph.AddPass(SubsurfaceClearPassName, GraphPassKind::Raster, GraphPassFlags::None,
                          accesses, [](GraphPassContext&) noexcept {});
        if (!cleared) {
            return Result<SubsurfaceSeparableOutputs>::Failure(cleared.Error());
        }
    }

    auto listRead = SubsurfaceListRead(graph, inputs);
    if (!listRead) {
        return Result<SubsurfaceSeparableOutputs>::Failure(listRead.Error());
    }

    const SubsurfaceSeparableConstants base = SubsurfaceSeparableBaseConstants(inputs);
    const uint32 halfResFlag = inputs.halfRes ? SubsurfaceSeparableFlagHalfRes : 0u;
    const uint32 cacheFlag =
        burley != nullptr && burley->profileIdCache ? SubsurfaceSeparableFlagProfileIdCache : 0u;
    const uint32 setupIndex =
        burley != nullptr ? SubsurfaceBurleySetupCsIndex : SubsurfaceSetupCsIndex;
    const SubsurfaceSeparableStep steps[] = {
        {burley != nullptr ? &SubsurfaceBurleySetupPassName : &SubsurfaceSetupPassName, "setup",
         setupIndex, SubsurfaceTileTypeAllNonPassthrough, halfResFlag | cacheFlag, GraphTexture{},
         outputs.setup},
        {burley != nullptr ? &SubsurfaceBurleyPassthroughPassName : &SubsurfacePassthroughPassName,
         "passthrough setup", setupIndex, SubsurfaceTileTypePassthrough,
         halfResFlag | cacheFlag | SubsurfaceSeparableFlagPassthrough, GraphTexture{},
         outputs.subpassTwo},
    };
    for (const SubsurfaceSeparableStep& step : steps) {
        if (auto added = AddSubsurfaceSeparableStep(graph, cache, shaders, opened, inputs, base,
                                                    listRead.Value(), step, outputs, burley);
            !added) {
            return Result<SubsurfaceSeparableOutputs>::Failure(added.Error());
        }
    }

    return Result<SubsurfaceSeparableOutputs>::Success(outputs);
}

Result<void> AddSubsurfaceSeparableBlurPasses(RenderGraph& graph, PipelineCache& cache,
                                              ShaderSet& shaders,
                                              const SubsurfaceSeparableShaders& opened,
                                              const SubsurfaceSeparableInputs& inputs,
                                              const SubsurfaceSeparableOutputs& outputs,
                                              bool skipBurley) noexcept {
    if (!SubsurfaceSeparableInputsValid(opened, inputs) || outputs.setup.IsNull() ||
        outputs.subpassOne.IsNull() || outputs.subpassTwo.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto listRead = SubsurfaceListRead(graph, inputs);
    if (!listRead) {
        return Result<void>::Failure(listRead.Error());
    }

    const SubsurfaceSeparableConstants base = SubsurfaceSeparableBaseConstants(inputs);
    // 강제 분리형은 AllNonPassthrough 목록, Burley 갈래는 SEPARABLE 목록이다(UE
    // ToSubsurfaceTileType).
    const uint32 listKind =
        skipBurley ? SubsurfaceTileTypeSeparable : SubsurfaceTileTypeAllNonPassthrough;
    const uint32 skipFlag = skipBurley ? SubsurfaceSeparableFlagSkipBurley : 0u;
    const SubsurfaceSeparableStep steps[] = {
        {&SubsurfaceHorizontalPassName, "horizontal", SubsurfaceSeparableCsIndex, listKind,
         skipFlag, outputs.setup, outputs.subpassOne},
        {&SubsurfaceVerticalPassName, "vertical", SubsurfaceSeparableCsIndex, listKind,
         skipFlag | SubsurfaceSeparableFlagVertical, outputs.subpassOne, outputs.subpassTwo},
    };
    for (const SubsurfaceSeparableStep& step : steps) {
        if (auto added = AddSubsurfaceSeparableStep(graph, cache, shaders, opened, inputs, base,
                                                    listRead.Value(), step, outputs, nullptr);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SubsurfaceSeparableOutputs>
AddSubsurfaceSeparablePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const SubsurfaceSeparableShaders& opened,
                             const SubsurfaceSeparableInputs& inputs) noexcept {
    auto outputs = AddSubsurfaceSetupPasses(graph, cache, shaders, opened, inputs, nullptr);
    if (!outputs) {
        return outputs;
    }

    if (auto blurred = AddSubsurfaceSeparableBlurPasses(graph, cache, shaders, opened, inputs,
                                                        outputs.Value(), false);
        !blurred) {
        return Result<SubsurfaceSeparableOutputs>::Failure(blurred.Error());
    }

    return outputs;
}

} // namespace rocks::render
