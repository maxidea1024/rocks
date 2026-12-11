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

// CS 번호(SubsurfaceSeparableShaders 배열 순)다.
constexpr uint32 SubsurfaceSetupCsIndex = 0;
constexpr uint32 SubsurfaceSeparableCsIndex = 1;
static_assert(SubsurfaceSeparableCsIndex + 1 == SubsurfaceSeparableShaders::Count,
              "the separable CS is the last subsurface scattering CS");
constexpr shader::ShaderTypeName SubsurfaceSeparableTypes[SubsurfaceSeparableShaders::Count] = {
    SubsurfaceSetupComputeType, SubsurfaceSeparableComputeType};

// 자원 이름(SubsurfaceSeparableParameters 멤버 — HLSL 이름)이다.
constexpr char TileListName[] = "tileList";
constexpr char TargetName[] = "subsurfaceTarget";
// 결과 텍스처 형식이다(UE PF_FloatRGBA).
constexpr graphics::PixelFormat SubsurfaceTextureFormat = graphics::PixelFormat::RGBA16Float;

graphics::PipelineBindingNames SubsurfaceSeparableBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = TileListName;
    names.writableTextures[0] = TargetName;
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

Result<GraphTexture> CreateSubsurfaceTexture(RenderGraph& graph, IntVec2 extent,
                                             const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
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

Result<SubsurfaceSeparableOutputs>
AddSubsurfaceSeparablePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                             const SubsurfaceSeparableShaders& opened,
                             const SubsurfaceSeparableInputs& inputs) noexcept {
    if (opened.entries[SubsurfaceSetupCsIndex] == NoShaderSetEntry || inputs.bindings == nullptr ||
        inputs.bindFailures == nullptr || inputs.sceneColor.IsNull() || inputs.depth.IsNull() ||
        inputs.gbufferB.IsNull() || inputs.gbufferD.IsNull() ||
        inputs.subsurfaceProfileAtlas.IsNull() || inputs.tiles.lists.IsNull() ||
        inputs.tiles.dispatch.IsNull()) {
        return Result<SubsurfaceSeparableOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const SubsurfaceViewport& viewport = inputs.tiles.viewport;
    SubsurfaceSeparableOutputs outputs;
    auto setup = CreateSubsurfaceTexture(graph, viewport.extent, "SubsurfaceSetup");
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

    // 셋 다 늘 0으로 지운다(32.8.4절 — 타일 밖을 읽는 이웃 표본이 0을 보고, 개수 0이면 아무도 읽지
    // 않는다). 그리기 없는 raster pass의 load clear다(UE AddClearUAVPass).
    {
        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(outputs.setup, GraphLoadAction::Clear, {0, 0, 0, 0})
            .RenderTarget(outputs.subpassOne, GraphLoadAction::Clear, {0, 0, 0, 0})
            .RenderTarget(outputs.subpassTwo, GraphLoadAction::Clear, {0, 0, 0, 0});
        auto cleared = graph.AddPass(SubsurfaceClearPassName, GraphPassKind::Raster,
                                     GraphPassFlags::HasSideEffects, accesses,
                                     [](GraphPassContext&) noexcept {});
        if (!cleared) {
            return Result<SubsurfaceSeparableOutputs>::Failure(cleared.Error());
        }
    }

    graphics::BufferViewDesc listDesc;
    listDesc.format = graphics::PixelFormat::R32Uint;
    listDesc.access = graphics::ViewAccess::Read;
    auto listRead = graph.CreateBufferView(inputs.tiles.lists, listDesc);
    if (!listRead) {
        return Result<SubsurfaceSeparableOutputs>::Failure(listRead.Error());
    }

    // 상수의 공통 칸이다.
    const IntVec2 tileDimension = inputs.tiles.tileDimension;
    const uint32 tileCount =
        static_cast<uint32>(tileDimension.x) * static_cast<uint32>(tileDimension.y);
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
    const SubsurfaceKernelRange kernel = SubsurfaceKernelForSampleSet(inputs.sampleSet);
    const uint32 halfResFlag = inputs.halfRes ? SubsurfaceSeparableFlagHalfRes : 0u;

    const SubsurfaceSeparableStep steps[] = {
        {&SubsurfaceSetupPassName, "setup", SubsurfaceSetupCsIndex,
         SubsurfaceTileTypeAllNonPassthrough, halfResFlag, GraphTexture{}, outputs.setup},
        {&SubsurfacePassthroughPassName, "passthrough setup", SubsurfaceSetupCsIndex,
         SubsurfaceTileTypePassthrough, halfResFlag | SubsurfaceSeparableFlagPassthrough,
         GraphTexture{}, outputs.subpassTwo},
        {&SubsurfaceHorizontalPassName, "horizontal", SubsurfaceSeparableCsIndex,
         SubsurfaceTileTypeAllNonPassthrough, 0u, outputs.setup, outputs.subpassOne},
        {&SubsurfaceVerticalPassName, "vertical", SubsurfaceSeparableCsIndex,
         SubsurfaceTileTypeAllNonPassthrough, SubsurfaceSeparableFlagVertical, outputs.subpassOne,
         outputs.subpassTwo},
    };

    for (const SubsurfaceSeparableStep& step : steps) {
        auto pipeline = SubsurfaceSeparablePipeline(cache, shaders, opened, step.index);
        if (!pipeline) {
            return Result<SubsurfaceSeparableOutputs>::Failure(pipeline.Error());
        }

        graphics::TextureViewDesc writeDesc;
        writeDesc.mipCount = 1;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto write = graph.CreateTextureView(step.target, writeDesc);
        SubsurfaceSeparableParameters* parameters =
            graph.AllocateParameters<SubsurfaceSeparableParameters>();
        if (!write || parameters == nullptr) {
            return Result<SubsurfaceSeparableOutputs>::Failure(!write ? write.Error()
                                                                      : ErrorCode::OutOfMemory);
        }

        parameters->tileList.view = listRead.Value();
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
        record.constants.controls = {step.listKind * tileCount, step.flags, kernel.column,
                                     kernel.count};
        GraphPassAccesses accesses(graph);
        accesses.BufferView(listRead.Value(), graphics::ResourceAccess::SrvCompute)
            .Buffer(inputs.tiles.dispatch, graphics::ResourceAccess::IndirectArgs)
            .Texture(inputs.gbufferB, graphics::ResourceAccess::SrvCompute);
        if (step.index == SubsurfaceSetupCsIndex) {
            parameters->sceneColorInput.texture = inputs.sceneColor;
            parameters->sceneDepth.texture = inputs.depth;
            parameters->gbufferB.texture = inputs.gbufferB;
            accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.depth, graphics::ResourceAccess::SrvCompute);
        } else {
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
        // 재합성이 SubpassTwo를 읽기 전(RS9b3c)에는 시험·진단만 결과를 읽는다 — 지우지 않게 side
        // effect로 둔다.
        auto added =
            graph.AddPass(*step.name, GraphPassKind::Compute, GraphPassFlags::HasSideEffects,
                          accesses, [record](GraphPassContext& pass) noexcept {
                              ExecuteSubsurfaceSeparable(pass, record);
                          });
        if (!added) {
            return Result<SubsurfaceSeparableOutputs>::Failure(added.Error());
        }
    }

    return Result<SubsurfaceSeparableOutputs>::Success(outputs);
}

} // namespace rocks::render
