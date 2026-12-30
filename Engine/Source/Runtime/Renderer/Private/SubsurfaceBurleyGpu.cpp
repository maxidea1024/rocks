#include <Renderer/SubsurfaceBurleyGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SubsurfaceBurley.h>
#include <Renderer/SubsurfaceSeparable.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/SubsurfaceBurleyLayout.h>
#include <Shared/SubsurfaceTileLayout.h>

// 화면 공간 산란 Burley AFIS 갈래 pass다(Docs/Design/Renderer 32.9절 RS9b4).
namespace rocks::render {

namespace {

TraceScopeName SubsurfaceBurleyClearPassName("Renderer.SubsurfaceBurleyProfileIdClear");
TraceScopeName SubsurfaceBurleyHistoryClearPassName("Renderer.SubsurfaceBurleyHistoryClear");
TraceScopeName SubsurfaceBurleyNoHistoryClearPassName("Renderer.SubsurfaceBurleyNoHistoryClear");
TraceScopeName SubsurfaceBurleyMipPassName("Renderer.SubsurfaceBurleyMip");
TraceScopeName SubsurfaceBurleySamplePassName("Renderer.SubsurfaceBurleySample");
TraceScopeName SubsurfaceBurleyVariancePassName("Renderer.SubsurfaceBurleyVariance");

// CS 번호(SubsurfaceBurleyShaders 배열 순)다.
constexpr uint32 BurleyClearIndex = 0;
constexpr uint32 BurleyMipIndex = 1;
constexpr uint32 BurleySampleIndex = 2;
constexpr uint32 BurleyVarianceIndex = 3;
static_assert(BurleyVarianceIndex + 1 == SubsurfaceBurleyShaders::Count,
              "the variance CS is the last Burley CS");
constexpr shader::ShaderTypeName SubsurfaceBurleyTypes[SubsurfaceBurleyShaders::Count] = {
    SubsurfaceBurleyProfileIdClearComputeType, SubsurfaceBurleyMipComputeType,
    SubsurfaceBurleySampleComputeType, SubsurfaceBurleyVarianceComputeType};
constexpr const char* SubsurfaceBurleyLabels[SubsurfaceBurleyShaders::Count] = {
    "profile id clear", "mip", "sample", "variance"};

// 자원 이름(SubsurfaceBurleyPassParameters 멤버 — HLSL 이름)이다.
constexpr char BurleyTileListName[] = "tileList";
constexpr char BurleyTileCountsName[] = "tileCounts";
constexpr char BurleyTargetName[] = "burleyTarget";
constexpr char BurleyHistoryTargetName[] = "historyTarget";
constexpr char BurleyProfileIdTargetName[] = "profileIdTarget";
// 결과 텍스처 형식(UE PF_FloatRGBA)과 profile id cache 형식이다(32.9.2절 — R8 정수 storage가 엔진
// 셰이더 계약에 없어 R32Uint).
constexpr graphics::PixelFormat BurleyTextureFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat ProfileIdFormat = graphics::PixelFormat::R32Uint;

graphics::PipelineBindingNames SubsurfaceBurleyBindingNames(uint32 index) noexcept {
    graphics::PipelineBindingNames names;
    if (index == BurleyClearIndex) {
        names.writableTextures[0] = BurleyProfileIdTargetName;
    } else if (index == BurleyMipIndex) {
        names.writableTextures[0] = BurleyTargetName;
    } else if (index == BurleySampleIndex) {
        names.bufferViews[0] = BurleyTileListName;
        names.bufferViews[1] = BurleyTileCountsName;
        names.writableTextures[0] = BurleyTargetName;
    } else {
        names.bufferViews[0] = BurleyTileListName;
        names.writableTextures[0] = BurleyTargetName;
        names.writableTextures[1] = BurleyHistoryTargetName;
    }

    return names;
}

// pass 람다가 값으로 잡는 기록이다. 간접 dispatch면 dispatch 버퍼·offset, 아니면 그룹 수다. mip
// CS는 원본 view의 기준 mip을 기록 때 장치 능력으로 정한다(TextureViewBaseMip).
struct SubsurfaceBurleyRecord {
    explicit SubsurfaceBurleyRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const SubsurfaceBurleyPassParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    GraphBuffer dispatch;
    uint64 dispatchOffset = 0;
    ComputeGroupCount groups;
    graphics::TextureViewDesc sourceDesc;
    bool sourceRange = false;
    SubsurfaceBurleyConstants constants{};
    uint32 index = BurleyClearIndex;
    uint32* failures = nullptr;
};

// 묶고 dispatch한다. 묶기 실패는 렌더러마다 Error 한 번이고 그 pass는 아무것도 하지 않는다.
void ExecuteSubsurfaceBurley(GraphPassContext& pass,
                             const SubsurfaceBurleyRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    SubsurfaceBurleyConstants constants = record.constants;
    if (record.sourceRange) {
        constants.controls.x =
            graphics::TextureViewBaseMip(pass.Device().Caps().features, record.sourceDesc);
    }

    const bool constantsSet =
        commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk();
    const bool bound = record.bindings.Apply(commands, record.slotMap) &&
                       pass.SetParameters(*record.resourceMap, record.parameters) && constantsSet;
    if (!bound) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer subsurface Burley {Pass} could not bind its constants or "
                       "resources; this frame's Burley scattering stays cleared",
                       SubsurfaceBurleyLabels[record.index]);
        }

        return;
    }

    if (!record.dispatch.IsNull()) {
        commands.DispatchIndirect(pass.Buffer(record.dispatch), record.dispatchOffset);
    } else {
        commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
    }
}

Result<graphics::PipelineHandle> SubsurfaceBurleyPipeline(PipelineCache& cache, ShaderSet& shaders,
                                                          const SubsurfaceBurleyShaders& opened,
                                                          uint32 index) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.entries[index];
    request.state.bindings = SubsurfaceBurleyBindingNames(index);
    request.state.drawConstantBytes = sizeof(SubsurfaceBurleyConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer subsurface Burley {Type} pipeline could not be created: {Error}",
                   SubsurfaceBurleyTypes[index].name, ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

Result<GraphTexture> CreateBurleyTexture(RenderGraph& graph, IntVec2 extent,
                                         graphics::PixelFormat format, bool renderTarget,
                                         const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(extent.x);
    desc.height = static_cast<uint32>(extent.y);
    desc.format = format;
    desc.usage = renderTarget
                     ? graphics::TextureUsage::Storage | graphics::TextureUsage::RenderTarget
                     : graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

// 8×8 그룹으로 size를 덮는 그룹 수다(CS는 64 스레드 1차원 — 그룹 번호 xy가 8×8 칸).
ComputeGroupCount BurleyTileGroups(IntVec2 size) noexcept {
    const uint32 side = SubsurfaceTileSize;
    return ComputeGroupCount{(static_cast<uint32>(size.x) + side - 1u) / side,
                             (static_cast<uint32>(size.y) + side - 1u) / side, 1u};
}

} // namespace

Result<void> OpenSubsurfaceBurley(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  SubsurfaceBurleyShaders& out) noexcept {
    const char* reason = nullptr;
    for (uint32 index = 0; index < SubsurfaceBurleyShaders::Count; ++index) {
        auto entry =
            shaders.FindEntry(SubsurfaceBurleyTypes[index].hash, shader::NoVertexInputType);
        if (!entry) {
            if (index == BurleyClearIndex && entry.Error() == ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            Log::Error(LogRenderer,
                       "Renderer subsurface Burley scattering needs {Type} in the engine shader "
                       "set (recook the engine shaders): {Error}",
                       SubsurfaceBurleyTypes[index].name, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer,
                       "Renderer subsurface Burley {Type} shared constant map failed: {Reason}",
                       SubsurfaceBurleyTypes[index].name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        auto resourceMap = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<SubsurfaceBurleyPassParameters>(), stages,
            SubsurfaceBurleyBindingNames(index), &reason);
        if (!resourceMap) {
            Log::Error(LogRenderer,
                       "Renderer subsurface Burley {Type} resource map failed: {Reason}",
                       SubsurfaceBurleyTypes[index].name, reason != nullptr ? reason : "no reason");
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

Result<SubsurfaceBurleyOutputs> AddSubsurfaceBurleyPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const SubsurfaceTileShaders& tileShaders, const SubsurfaceSeparableShaders& separableShaders,
    const SubsurfaceBurleyShaders& opened, const SubsurfaceBurleyPassInputs& inputs) noexcept {
    const SubsurfaceSeparableInputs& separable = inputs.separable;
    if (opened.entries[BurleyClearIndex] == NoShaderSetEntry || inputs.gbufferA.IsNull() ||
        separable.depth.IsNull() || separable.bindings == nullptr ||
        separable.bindFailures == nullptr || separable.tiles.lists.IsNull() ||
        separable.tiles.counts.IsNull() || separable.tiles.dispatch.IsNull()) {
        return Result<SubsurfaceBurleyOutputs>::Failure(ErrorCode::InvalidArgument);
    }

    const SubsurfaceViewport& viewport = separable.tiles.viewport;
    const IntVec2 tileDimension = separable.tiles.tileDimension;
    const uint32 tileCount =
        static_cast<uint32>(tileDimension.x) * static_cast<uint32>(tileDimension.y);
    SubsurfaceBurleyOutputs outputs;
    outputs.setupMipCount = SubsurfaceBurleySetupMipCount(viewport.extent);
    // profile id cache(끔이면 1×1 — 셰이더가 읽지 않는다)와 새 history다.
    auto profileIds =
        CreateBurleyTexture(graph, inputs.profileIdCache ? viewport.extent : IntVec2(1, 1),
                            ProfileIdFormat, false, "SubsurfaceBurleyProfileIds");
    auto history = CreateBurleyTexture(graph, viewport.extent, BurleyTextureFormat, true,
                                       "SubsurfaceBurleyQualityHistory");
    if (!profileIds || !history) {
        return Result<SubsurfaceBurleyOutputs>::Failure(!profileIds ? profileIds.Error()
                                                                    : history.Error());
    }

    outputs.profileIds = profileIds.Value();
    outputs.history = history.Value();
    // 상수의 공통 칸이다(CPU 기준 SubsurfaceBurleyPixel과 같은 float 값).
    const float inverseX = 1.0f / static_cast<float>(viewport.extent.x);
    const float inverseY = 1.0f / static_cast<float>(viewport.extent.y);
    SubsurfaceBurleyConstants base{};
    base.outputRect = {viewport.rectMin.x, viewport.rectMin.y,
                       viewport.rectMin.x + viewport.rectSize.x,
                       viewport.rectMin.y + viewport.rectSize.y};
    base.outputExtents = {inverseX, inverseY, static_cast<float>(viewport.extent.x),
                          static_cast<float>(viewport.extent.y)};
    const Vec4d bilinearRange = SubsurfaceInputBilinearRange(viewport);
    base.inputBilinear = {static_cast<float>(bilinearRange.x), static_cast<float>(bilinearRange.y),
                          static_cast<float>(bilinearRange.z), static_cast<float>(bilinearRange.w)};
    base.burley = {static_cast<float>(separable.sssScaleX), static_cast<float>(viewport.rectSize.x),
                   inputs.jitterUv.x, inputs.jitterUv.y};
    const uint32 flags = (separable.halfRes ? SubsurfaceBurleyFlagHalfRes : 0u) |
                         (inputs.profileIdCache ? SubsurfaceBurleyFlagProfileIdCache : 0u) |
                         (inputs.bilateralNormal ? SubsurfaceBurleyFlagBilateralNormal : 0u) |
                         (inputs.velocity.IsNull() ? 0u : SubsurfaceBurleyFlagVelocity);
    base.controls = {SubsurfaceTileTypeAfis * tileCount, flags, inputs.numSamplesOverride,
                     inputs.minMipsTileCount};
    // clipToPrevClip의 열 0·1·3(이전 clip x·y·w)이다.
    shader::ShaderFloat4* const prevClipColumns[] = {&base.prevClipX, &base.prevClipY,
                                                     &base.prevClipW};
    const int32 prevClipColumnIndices[] = {0, 1, 3};
    for (int32 column = 0; column < 3; ++column) {
        const int32 source = prevClipColumnIndices[column];
        *prevClipColumns[column] = {static_cast<float>(inputs.clipToPrevClip.At(0, source)),
                                    static_cast<float>(inputs.clipToPrevClip.At(1, source)),
                                    static_cast<float>(inputs.clipToPrevClip.At(2, source)),
                                    static_cast<float>(inputs.clipToPrevClip.At(3, source))};
    }

    // history가 없으면 지운 1×1 검정을 묶는다(UE RegisterExternalRenderTarget — 32.9.5절).
    // velocity가 없으면 같은 텍스처를 묶고 표지로 읽지 않는다.
    GraphTexture historyBound = inputs.history;
    GraphTexture noHistory;
    if (historyBound.IsNull() || inputs.velocity.IsNull()) {
        auto black = CreateBurleyTexture(graph, IntVec2(1, 1), BurleyTextureFormat, true,
                                         "SubsurfaceBurleyNoHistory");
        if (!black) {
            return Result<SubsurfaceBurleyOutputs>::Failure(black.Error());
        }

        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(black.Value(), GraphLoadAction::Clear, {0, 0, 0, 0});
        auto cleared =
            graph.AddPass(SubsurfaceBurleyNoHistoryClearPassName, GraphPassKind::Raster,
                          GraphPassFlags::None, accesses, [](GraphPassContext&) noexcept {});
        if (!cleared) {
            return Result<SubsurfaceBurleyOutputs>::Failure(cleared.Error());
        }

        if (historyBound.IsNull()) {
            historyBound = black.Value();
        }

        noHistory = black.Value();
    }

    const GraphTexture velocityBound = inputs.velocity.IsNull() ? noHistory : inputs.velocity;
    // PassOne·PassTwo의 재투영 입력을 묶는다(같은 텍스처는 한 번만 접근으로 적는다).
    const auto bindReprojection = [&](SubsurfaceBurleyPassParameters& parameters,
                                      GraphPassAccesses& accesses) noexcept {
        parameters.sceneDepth.texture = separable.depth;
        parameters.sceneVelocity.texture = velocityBound;
        parameters.burleyHistory.texture = historyBound;
        accesses.Texture(separable.depth, graphics::ResourceAccess::SrvCompute)
            .Texture(historyBound, graphics::ResourceAccess::SrvCompute);
        if (velocityBound != historyBound) {
            accesses.Texture(velocityBound, graphics::ResourceAccess::SrvCompute);
        }
    };

    // 한 pass를 넣는 도우미다.
    const auto addPass = [&](uint32 index, TraceScopeName& name, SubsurfaceBurleyRecord& record,
                             GraphPassAccesses& accesses) noexcept -> Result<void> {
        auto pipeline = SubsurfaceBurleyPipeline(cache, shaders, opened, index);
        if (!pipeline) {
            return Result<void>::Failure(pipeline.Error());
        }

        record.slotMap = opened.slotMaps[index];
        record.resourceMap = opened.resources[index].Get();
        record.pipeline = pipeline.Value();
        record.index = index;
        record.failures = separable.bindFailures;
        auto added = graph.AddPass(
            name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
            [record](GraphPassContext& pass) noexcept { ExecuteSubsurfaceBurley(pass, record); });
        return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    };
    const auto writeView = [&](GraphTexture texture,
                               uint32 mip) noexcept -> Result<GraphTextureView> {
        graphics::TextureViewDesc desc;
        desc.firstMip = mip;
        desc.mipCount = 1;
        desc.access = graphics::ViewAccess::ReadWrite;
        return graph.CreateTextureView(texture, desc);
    };

    // 1. profile id cache를 무효로 지운다(32.9.2절 — UE는 지우지 않는다).
    {
        auto write = writeView(outputs.profileIds, 0);
        SubsurfaceBurleyPassParameters* parameters =
            graph.AllocateParameters<SubsurfaceBurleyPassParameters>();
        if (!write || parameters == nullptr) {
            return Result<SubsurfaceBurleyOutputs>::Failure(!write ? write.Error()
                                                                   : ErrorCode::OutOfMemory);
        }

        parameters->profileIdTarget.view = write.Value();
        SubsurfaceBurleyRecord record(*separable.bindings);
        record.parameters = parameters;
        record.constants = base;
        record.constants.outputExtents.z =
            static_cast<float>(inputs.profileIdCache ? viewport.extent.x : 1);
        record.constants.outputExtents.w =
            static_cast<float>(inputs.profileIdCache ? viewport.extent.y : 1);
        record.groups = BurleyTileGroups(inputs.profileIdCache ? viewport.extent : IntVec2(1, 1));
        GraphPassAccesses accesses(graph);
        accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        if (auto added = addPass(BurleyClearIndex, SubsurfaceBurleyClearPassName, record, accesses);
            !added) {
            return Result<SubsurfaceBurleyOutputs>::Failure(added.Error());
        }
    }

    // 2. Burley setup(main·passthrough)이다.
    SubsurfaceBurleySetupInputs setupInputs;
    setupInputs.setupMipCount = outputs.setupMipCount;
    setupInputs.profileIds = outputs.profileIds;
    setupInputs.profileIdCache = inputs.profileIdCache;
    auto scattered =
        AddSubsurfaceSetupPasses(graph, cache, shaders, separableShaders, separable, &setupInputs);
    if (!scattered) {
        return Result<SubsurfaceBurleyOutputs>::Failure(scattered.Error());
    }

    outputs.scattered = scattered.Value();
    // 3. 종류 목록(AFIS·SEPARABLE)이다.
    if (auto listed = AddSubsurfaceTileTypeListPass(
            graph, cache, shaders, tileShaders, separable.tiles, outputs.scattered.tileTypeFlags,
            separable.bindings, separable.bindFailures);
        !listed) {
        return Result<SubsurfaceBurleyOutputs>::Failure(listed.Error());
    }

    // 4. Setup mip 1…이다(늘 만든다 — 쓸지는 셰이더가 AFIS 개수와 문턱으로 정한다, 32.9.2절).
    for (uint32 mip = 1; mip < outputs.setupMipCount; ++mip) {
        graphics::TextureViewDesc sourceDesc;
        sourceDesc.firstMip = mip - 1u;
        sourceDesc.mipCount = 1;
        sourceDesc.access = graphics::ViewAccess::Read;
        auto read = graph.CreateTextureView(outputs.scattered.setup, sourceDesc);
        auto write = writeView(outputs.scattered.setup, mip);
        SubsurfaceBurleyPassParameters* parameters =
            graph.AllocateParameters<SubsurfaceBurleyPassParameters>();
        if (!read || !write || parameters == nullptr) {
            return Result<SubsurfaceBurleyOutputs>::Failure(!read    ? read.Error()
                                                            : !write ? write.Error()
                                                                     : ErrorCode::OutOfMemory);
        }

        parameters->burleySetup.view = read.Value();
        parameters->burleyTarget.view = write.Value();
        const IntVec2 destination = SubsurfaceBurleyMipExtent(viewport.extent, mip);
        const IntVec2 source = SubsurfaceBurleyMipExtent(viewport.extent, mip - 1u);
        SubsurfaceBurleyRecord record(*separable.bindings);
        record.parameters = parameters;
        record.constants = base;
        record.constants.outputRect = {destination.x, destination.y, source.x, source.y};
        record.constants.controls.x = 0u;
        record.sourceDesc = sourceDesc;
        record.sourceRange = true;
        record.groups = BurleyTileGroups(destination);
        GraphPassAccesses accesses(graph);
        accesses.TextureView(read.Value(), graphics::ResourceAccess::SrvCompute)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        if (auto added = addPass(BurleyMipIndex, SubsurfaceBurleyMipPassName, record, accesses);
            !added) {
            return Result<SubsurfaceBurleyOutputs>::Failure(added.Error());
        }
    }

    // Setup 전체 mip 사슬의 읽기 view(PassOne·PassTwo)다.
    graphics::TextureViewDesc setupDesc;
    setupDesc.mipCount = outputs.setupMipCount;
    setupDesc.access = graphics::ViewAccess::Read;
    auto setupRead = graph.CreateTextureView(outputs.scattered.setup, setupDesc);
    if (!setupRead) {
        return Result<SubsurfaceBurleyOutputs>::Failure(setupRead.Error());
    }

    graphics::BufferViewDesc uintRead;
    uintRead.format = graphics::PixelFormat::R32Uint;
    uintRead.access = graphics::ViewAccess::Read;
    auto listRead = graph.CreateBufferView(separable.tiles.lists, uintRead);
    auto countsRead = graph.CreateBufferView(separable.tiles.counts, uintRead);
    if (!listRead || !countsRead) {
        return Result<SubsurfaceBurleyOutputs>::Failure(!listRead ? listRead.Error()
                                                                  : countsRead.Error());
    }

    const uint64 afisOffset =
        static_cast<uint64>(SubsurfaceTileTypeAfis) * SubsurfaceTileDispatchUints * sizeof(uint32);
    // 5. PassOne(AFIS): Setup → SubpassOne이다.
    {
        auto write = writeView(outputs.scattered.subpassOne, 0);
        SubsurfaceBurleyPassParameters* parameters =
            graph.AllocateParameters<SubsurfaceBurleyPassParameters>();
        if (!write || parameters == nullptr) {
            return Result<SubsurfaceBurleyOutputs>::Failure(!write ? write.Error()
                                                                   : ErrorCode::OutOfMemory);
        }

        parameters->gbufferA.texture = inputs.gbufferA;
        parameters->gbufferB.texture = separable.gbufferB;
        parameters->gbufferD.texture = separable.gbufferD;
        parameters->subsurfaceProfileAtlas.texture = separable.subsurfaceProfileAtlas;
        parameters->burleySetup.view = setupRead.Value();
        parameters->burleyProfileIds.texture = outputs.profileIds;
        parameters->tileList.view = listRead.Value();
        parameters->tileCounts.view = countsRead.Value();
        parameters->burleyTarget.view = write.Value();
        SubsurfaceBurleyRecord record(*separable.bindings);
        record.parameters = parameters;
        record.constants = base;
        record.dispatch = separable.tiles.dispatch;
        record.dispatchOffset = afisOffset;
        GraphPassAccesses accesses(graph);
        bindReprojection(*parameters, accesses);
        accesses.Texture(inputs.gbufferA, graphics::ResourceAccess::SrvCompute)
            .Texture(separable.gbufferB, graphics::ResourceAccess::SrvCompute)
            .Texture(separable.gbufferD, graphics::ResourceAccess::SrvCompute)
            .Texture(separable.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvCompute)
            .TextureView(setupRead.Value(), graphics::ResourceAccess::SrvCompute)
            .Texture(outputs.profileIds, graphics::ResourceAccess::SrvCompute)
            .BufferView(listRead.Value(), graphics::ResourceAccess::SrvCompute)
            .BufferView(countsRead.Value(), graphics::ResourceAccess::SrvCompute)
            .Buffer(separable.tiles.dispatch, graphics::ResourceAccess::IndirectArgs)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
        if (auto added =
                addPass(BurleySampleIndex, SubsurfaceBurleySamplePassName, record, accesses);
            !added) {
            return Result<SubsurfaceBurleyOutputs>::Failure(added.Error());
        }
    }

    // 6. 분리형 가로·세로(SEPARABLE, Burley 픽셀 건너뜀)다.
    if (auto blurred = AddSubsurfaceSeparableBlurPasses(graph, cache, shaders, separableShaders,
                                                        separable, outputs.scattered, true);
        !blurred) {
        return Result<SubsurfaceBurleyOutputs>::Failure(blurred.Error());
    }

    // 7. 새 history를 지운다(32.9.2절 — UE는 AFIS 밖을 정의하지 않는다).
    {
        GraphPassAccesses accesses(graph);
        accesses.RenderTarget(outputs.history, GraphLoadAction::Clear, {0, 0, 0, 0});
        auto cleared =
            graph.AddPass(SubsurfaceBurleyHistoryClearPassName, GraphPassKind::Raster,
                          GraphPassFlags::None, accesses, [](GraphPassContext&) noexcept {});
        if (!cleared) {
            return Result<SubsurfaceBurleyOutputs>::Failure(cleared.Error());
        }
    }

    // 8. PassTwo(AFIS): SubpassOne → SubpassTwo·history다.
    {
        auto write = writeView(outputs.scattered.subpassTwo, 0);
        auto historyWrite = writeView(outputs.history, 0);
        SubsurfaceBurleyPassParameters* parameters =
            graph.AllocateParameters<SubsurfaceBurleyPassParameters>();
        if (!write || !historyWrite || parameters == nullptr) {
            return Result<SubsurfaceBurleyOutputs>::Failure(!write ? write.Error()
                                                            : !historyWrite
                                                                ? historyWrite.Error()
                                                                : ErrorCode::OutOfMemory);
        }

        parameters->gbufferB.texture = separable.gbufferB;
        parameters->gbufferD.texture = separable.gbufferD;
        parameters->subsurfaceProfileAtlas.texture = separable.subsurfaceProfileAtlas;
        parameters->burleySetup.view = setupRead.Value();
        parameters->burleyInput.texture = outputs.scattered.subpassOne;
        parameters->tileList.view = listRead.Value();
        parameters->burleyTarget.view = write.Value();
        parameters->historyTarget.view = historyWrite.Value();
        SubsurfaceBurleyRecord record(*separable.bindings);
        record.parameters = parameters;
        record.constants = base;
        record.dispatch = separable.tiles.dispatch;
        record.dispatchOffset = afisOffset;
        GraphPassAccesses accesses(graph);
        bindReprojection(*parameters, accesses);
        accesses.Texture(separable.gbufferB, graphics::ResourceAccess::SrvCompute)
            .Texture(separable.gbufferD, graphics::ResourceAccess::SrvCompute)
            .Texture(separable.subsurfaceProfileAtlas, graphics::ResourceAccess::SrvCompute)
            .TextureView(setupRead.Value(), graphics::ResourceAccess::SrvCompute)
            .Texture(outputs.scattered.subpassOne, graphics::ResourceAccess::SrvCompute)
            .BufferView(listRead.Value(), graphics::ResourceAccess::SrvCompute)
            .Buffer(separable.tiles.dispatch, graphics::ResourceAccess::IndirectArgs)
            .TextureView(write.Value(), graphics::ResourceAccess::UavCompute)
            .TextureView(historyWrite.Value(), graphics::ResourceAccess::UavCompute);
        if (auto added =
                addPass(BurleyVarianceIndex, SubsurfaceBurleyVariancePassName, record, accesses);
            !added) {
            return Result<SubsurfaceBurleyOutputs>::Failure(added.Error());
        }
    }

    return Result<SubsurfaceBurleyOutputs>::Success(outputs);
}

} // namespace rocks::render
