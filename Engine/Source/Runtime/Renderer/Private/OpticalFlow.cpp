#include <Renderer/OpticalFlow.h>

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Renderer/FsrUpscalerMath.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/OpticalFlowShaderParameters.h>
#include <RendererShaders/OpticalFlowShaderParameters.shaderparams.h>

// optical flow host다(Docs/Design/Renderer 57.5절 FG1b). FFX1 dispatch와 다른 점은 같은 절
// 개정 822에 있다. host 쪽은 네 가지다: 히스토그램 두 벌, 검색의 입력과 출력 분리, 흐름 크기로 센
// 검색 범위, 이력이 없을 때의 대신 입력.
namespace rocks::render {

namespace {

// passes_의 번호다.
enum class OpticalFlowPass : uint32 {
    PrepareLuma,
    LumaPyramid,
    SceneHistogram,
    SceneChange,
    Search,
    Filter,
    Upscale
};

TraceScopeName PrepareLumaPassName("Renderer.OpticalFlowPrepareLuma");
TraceScopeName LumaPyramidPassName("Renderer.OpticalFlowLumaPyramid");
TraceScopeName SceneHistogramPassName("Renderer.OpticalFlowSceneHistogram");
TraceScopeName SceneChangePassName("Renderer.OpticalFlowSceneChange");
TraceScopeName SearchPassName("Renderer.OpticalFlowSearch");
TraceScopeName FilterPassName("Renderer.OpticalFlowFilter");
TraceScopeName UpscalePassName("Renderer.OpticalFlowUpscale");
TraceScopeName ClearPassName("Renderer.OpticalFlowClear");

constexpr graphics::PixelFormat LumaFormat = graphics::PixelFormat::R8Uint;
constexpr graphics::PixelFormat CounterFormat = graphics::PixelFormat::R32Uint;
constexpr graphics::PixelFormat HistogramFormat = graphics::PixelFormat::R32Float;
constexpr graphics::PixelFormat FlowFormat = graphics::PixelFormat::RG16Sint;

// 이력 하나의 텍스처 수다(luma 짝, 히스토그램 짝, 장면 바뀜).
constexpr usize HistoryTextureCount = 5;

IntVec2 HalfUp(IntVec2 size) noexcept {
    return IntVec2((size.x + 1) / 2, (size.y + 1) / 2);
}

ComputeGroupCount FlowGroupsOf(IntVec2 size, uint32 groupX, uint32 groupY) noexcept {
    return GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y), groupX, groupY);
}

UpscalerComputePassInfo MakePassInfo(const shader::ShaderTypeName& type,
                                     const shader::ShaderParameterLayout& layout,
                                     TraceScopeName& name, const char* what) noexcept {
    UpscalerComputePassInfo info;
    info.type = &type;
    info.layout = &layout;
    info.rootBytes = sizeof(OpticalFlowConstants);
    info.name = &name;
    info.what = what;
    return info;
}

// pass의 고정 정보와 쓰기 텍스처 이름(slot 순서)이다.
UpscalerComputePassInfo PassInfoOf(OpticalFlowPass pass,
                                   const shader::ShaderTypeName& searchType) noexcept {
    UpscalerComputePassInfo info;
    switch (pass) {
    case OpticalFlowPass::PrepareLuma:
        info = MakePassInfo(OpticalFlowPrepareLumaComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowPrepareLumaParameters>(),
                            PrepareLumaPassName, "optical flow luma");
        info.bindings.writableTextures[0] = "opticalFlowLumaTarget";
        break;
    case OpticalFlowPass::LumaPyramid:
        info = MakePassInfo(OpticalFlowLumaPyramidComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowLumaPyramidParameters>(),
                            LumaPyramidPassName, "optical flow luma pyramid");
        info.bindings.writableTextures[0] = "opticalFlowLumaMip1Target";
        info.bindings.writableTextures[1] = "opticalFlowLumaMip2Target";
        info.bindings.writableTextures[2] = "opticalFlowLumaMip3Target";
        info.bindings.writableTextures[3] = "opticalFlowLumaMip4Target";
        info.bindings.writableTextures[4] = "opticalFlowLumaMip5Target";
        info.bindings.writableTextures[5] = "opticalFlowLumaMip6Target";
        break;
    case OpticalFlowPass::SceneHistogram:
        info = MakePassInfo(OpticalFlowSceneHistogramComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowSceneHistogramParameters>(),
                            SceneHistogramPassName, "optical flow scene histogram");
        info.bindings.writableTextures[0] = "opticalFlowHistogramTarget";
        break;
    case OpticalFlowPass::SceneChange:
        info = MakePassInfo(OpticalFlowSceneChangeComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowSceneChangeParameters>(),
                            SceneChangePassName, "optical flow scene change");
        info.bindings.writableTextures[0] = "opticalFlowNextHistogramTarget";
        info.bindings.writableTextures[1] = "opticalFlowDivergenceTarget";
        info.bindings.writableTextures[2] = "opticalFlowSceneChangeTarget";
        break;
    case OpticalFlowPass::Search:
        info =
            MakePassInfo(searchType, shader::ShaderParameterLayoutOf<OpticalFlowSearchParameters>(),
                         SearchPassName, "optical flow search");
        info.bindings.writableTextures[0] = "opticalFlowTarget";
        break;
    case OpticalFlowPass::Filter:
        info = MakePassInfo(OpticalFlowFilterComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowFilterParameters>(),
                            FilterPassName, "optical flow filter");
        info.bindings.writableTextures[0] = "opticalFlowTarget";
        break;
    case OpticalFlowPass::Upscale:
        info = MakePassInfo(OpticalFlowUpscaleComputeType,
                            shader::ShaderParameterLayoutOf<OpticalFlowUpscaleParameters>(),
                            UpscalePassName, "optical flow upscale");
        info.bindings.writableTextures[0] = "opticalFlowNextLevelTarget";
        break;
    }

    return info;
}

// texture mip 하나의 읽기 view다.
Result<GraphTextureView> ReadMip(RenderGraph& graph, GraphTexture texture, uint32 mip) noexcept {
    graphics::TextureViewDesc desc;
    desc.firstMip = mip;
    desc.mipCount = 1;
    return graph.CreateTextureView(texture, desc);
}

bool IsValidInput(const OpticalFlowInputs& inputs) noexcept {
    if (inputs.color.IsNull() || inputs.engineShaders == nullptr) {
        Log::Error(LogRenderer,
                   "Renderer optical flow needs the window color and the engine shaders");
        return false;
    }

    if (inputs.transferFunction != OpticalFlowTransferSdr &&
        inputs.transferFunction != OpticalFlowTransferScRgb) {
        Log::Error(LogRenderer, "Renderer optical flow does not know transfer function {Transfer}",
                   inputs.transferFunction);
        return false;
    }

    if (inputs.transferFunction == OpticalFlowTransferScRgb &&
        !(inputs.luminance.x >= 0.0f && inputs.luminance.y > inputs.luminance.x)) {
        Log::Error(LogRenderer,
                   "Renderer optical flow needs a luminance range for scRGB (minimum {Minimum}, "
                   "maximum {Maximum})",
                   inputs.luminance.x, inputs.luminance.y);
        return false;
    }

    return true;
}

// 이력이 없을 때 앞 히스토그램 자리에 묶는 고른 분포다(칸마다 1 ÷ 칸 수).
Result<GraphTexture> CreateFlatHistogram(RenderGraph& graph) noexcept {
    float values[OpticalFlowHistogramWidth];
    for (float& value : values) {
        value = 1.0f / static_cast<float>(OpticalFlowHistogramBins);
    }

    return CreateUpscalerConstantTexture(
        graph, OpticalFlowHistogramWidth, HistogramFormat,
        Span<const uint8>(reinterpret_cast<const uint8*>(values), sizeof(values)),
        "OpticalFlowFlatHistogram");
}

// 이력 텍스처 하나를 이번 그래프에 연결한 것이다.
struct HistoryBinding {
    RenderHandle* handle = nullptr;
    GraphTexture texture;
};

// 앞 프레임이 남긴 이력 텍스처를 들인다. mips는 만들 때의 단계 수와 같아야 한다.
Result<GraphTexture> ImportHistoryTexture(RenderGraph& graph, RenderHandle handle, uint32 mips,
                                          const char* name) noexcept {
    GraphImportOptions options;
    options.mipLevels = mips;
    return graph.ImportTexture(handle, name, options);
}

// 이력 텍스처를 들이거나(handle이 있음) 새로 만든다.
Result<GraphTexture> OpenHistoryTexture(RenderGraph& graph, RenderHandle handle, IntVec2 size,
                                        graphics::PixelFormat format, uint32 mips,
                                        const char* name) noexcept {
    return handle.IsNull() ? CreateUpscalerTexture(graph, static_cast<uint32>(size.x),
                                                   static_cast<uint32>(size.y), format, name, mips)
                           : ImportHistoryTexture(graph, handle, mips, name);
}

} // namespace

Result<OpticalFlowPlan> MakeOpticalFlowPlan(IntVec2 size) noexcept {
    if (size.x < OpticalFlowMinimumSize || size.y < OpticalFlowMinimumSize) {
        return Result<OpticalFlowPlan>::Failure(ErrorCode::InvalidArgument);
    }

    OpticalFlowPlan plan;
    plan.luma = FlowGroupsOf(size, OpticalFlowLumaGroupPixels, OpticalFlowLumaGroupPixels);
    const FsrSpdSetup spd =
        ComputeFsrSpdSetup(0, 0, static_cast<uint32>(size.x), static_cast<uint32>(size.y));
    plan.pyramid = ComputeGroupCount{spd.groupsX, spd.groupsY, 1};

    // 화면을 가로로 나눈 한 칸을 thread 하나가 네 픽셀씩 읽는다(FFX1과 같은 버림 나눗셈).
    constexpr uint32 PixelsPerThread = 4;
    const uint32 strataThreads =
        static_cast<uint32>(size.x) / PixelsPerThread / OpticalFlowHistogramsPerAxis;
    constexpr uint32 HistogramCount = OpticalFlowHistogramsPerAxis * OpticalFlowHistogramsPerAxis;
    plan.histogram = ComputeGroupCount{
        GroupsFor(strataThreads, OpticalFlowHistogramGroupPixels / PixelsPerThread),
        OpticalFlowHistogramGroupsY, HistogramCount};
    plan.sceneChange = ComputeGroupCount{HistogramCount, OpticalFlowHistogramShifts, 1};

    constexpr int32 Block = static_cast<int32>(OpticalFlowBlockSize);
    IntVec2 flow((size.x + Block - 1) / Block, (size.y + Block - 1) / Block);
    for (uint32 level = 0; level < OpticalFlowLevelCount; ++level) {
        plan.flowSize[level] = flow;
        plan.search[level] =
            FlowGroupsOf(flow, OpticalFlowSearchGroupBlocks, OpticalFlowSearchGroupBlocks);
        plan.filter[level] = FlowGroupsOf(flow, OpticalFlowFilterGroupX, OpticalFlowFilterGroupY);
        plan.upscale[level] = level == 0
                                  ? ComputeGroupCount{0, 0, 0}
                                  : FlowGroupsOf(plan.flowSize[level - 1], OpticalFlowUpscaleGroup,
                                                 OpticalFlowUpscaleGroup);
        flow = HalfUp(flow);
    }

    return Result<OpticalFlowPlan>::Success(plan);
}

OpticalFlowHistory::OpticalFlowHistory(Allocator& allocator) noexcept : retired_(allocator) {
}

OpticalFlowHistory::~OpticalFlowHistory() {
    ROCKS_ASSERT(IsEmpty() && retired_.Size() == 0);
}

void OpticalFlowHistory::Release() noexcept {
    RenderHandle* const handles[HistoryTextureCount] = {&luma_[0], &luma_[1], &histogram_[0],
                                                        &histogram_[1], &sceneChange_};
    for (RenderHandle* handle : handles) {
        if (!handle->IsNull()) {
            // AddPasses가 텍스처를 만들기 앞에서 자리를 잡아 두었으므로 실패하지 않는다.
            [[maybe_unused]] const bool added = static_cast<bool>(retired_.TryPushBack(*handle));
            ROCKS_ASSERT(added);
            *handle = RenderHandle{};
        }
    }

    size_ = IntVec2();
    writeIndex_ = 0;
    frameIndex_ = 0;
}

void OpticalFlowHistory::TakeRetiredHandles(Array<RenderHandle>& retired) noexcept {
    usize taken = 0;
    while (taken < retired_.Size() && retired.TryPushBack(retired_[taken])) {
        ++taken;
    }

    if (taken != 0) {
        (void)retired_.TryRemoveAt(0, taken);
    }
}

bool OpticalFlowHistory::IsEmpty() const noexcept {
    return luma_[0].IsNull() && luma_[1].IsNull() && histogram_[0].IsNull() &&
           histogram_[1].IsNull() && sceneChange_.IsNull();
}

OpticalFlow::OpticalFlow(Allocator& allocator, const shader::ShaderTypeName& searchType) noexcept
    : allocator_(&allocator), searchType_(&searchType) {
}

OpticalFlow::~OpticalFlow() = default;

bool OpticalFlow::IsSupported(const graphics::DeviceCaps& caps,
                              const ShaderSet& engineShaders) noexcept {
    return IsDeviceSupported(caps) &&
           static_cast<bool>(engineShaders.FindEntry(OpticalFlowSearchComputeType.hash));
}

bool OpticalFlow::IsDeviceSupported(const graphics::DeviceCaps& caps) noexcept {
    const graphics::DeviceFeatures& features = caps.features;
    return features.computeShaders && features.storageImageExtendedFormats &&
           features.textureViewRanges;
}

void OpticalFlow::Reset() noexcept {
    for (UpscalerComputePass& pass : passes_) {
        pass.Reset();
    }

    set_ = nullptr;
    epoch_ = 0;
}

Result<void> OpticalFlow::OpenShaders(ShaderSet& set) noexcept {
    if (set_ == &set && epoch_ == set.Epoch()) {
        return Result<void>::Success();
    }

    Reset();
    for (uint32 index = 0; index < PassCount; ++index) {
        const UpscalerComputePassInfo info =
            PassInfoOf(static_cast<OpticalFlowPass>(index), *searchType_);
        if (auto opened =
                passes_[index].Open(*allocator_, set, info, nullptr, missingShadersLogged_);
            !opened) {
            Reset();
            return opened;
        }
    }

    set_ = &set;
    epoch_ = set.Epoch();
    return Result<void>::Success();
}

Result<OpticalFlowResult> OpticalFlow::AddPasses(RenderGraph& graph, PipelineCache& cache,
                                                 OpticalFlowHistory& history,
                                                 const OpticalFlowInputs& inputs) noexcept {
    using ResultType = Result<OpticalFlowResult>;
    if (!IsValidInput(inputs)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto planned = MakeOpticalFlowPlan(inputs.size);
    if (!planned) {
        Log::Error(LogRenderer,
                   "Renderer optical flow needs a window of at least {Minimum} pixels on each side "
                   "(got {Width}x{Height})",
                   OpticalFlowMinimumSize, inputs.size.x, inputs.size.y);
        return ResultType::Failure(planned.Error());
    }

    const OpticalFlowPlan& plan = planned.Value();
    ShaderSet& set = *inputs.engineShaders;
    if (auto opened = OpenShaders(set); !opened) {
        return ResultType::Failure(opened.Error());
    }

    // 지금 가진 텍스처와 이번에 만들 텍스처를 모두 반납할 자리다. 그래서 Release는 실패하지 않는다.
    if (auto reserved =
            history.retired_.TryReserve(history.retired_.Size() + 2 * HistoryTextureCount);
        !reserved) {
        return ResultType::Failure(reserved.Error());
    }

    if (history.size_ != inputs.size) {
        history.Release();
    }

    const bool reset = inputs.reset || history.sceneChange_.IsNull() ||
                       history.transferFunction_ != inputs.transferFunction ||
                       (inputs.transferFunction == OpticalFlowTransferScRgb &&
                        history.luminance_ != inputs.luminance);
    const uint32 write = history.writeIndex_;
    const uint32 read = write ^ 1u;
    const uint32 frameIndex = reset ? 0u : history.frameIndex_;
    const IntVec2 histogramSize(static_cast<int32>(OpticalFlowHistogramWidth), 1);
    const IntVec2 sceneChangeSize(static_cast<int32>(OpticalFlowSceneChangeWidth), 1);

    // 이력 텍스처다. 쓰는 것은 첫 두 프레임에 하나씩 만들어진다.
    static constexpr const char* LumaNames[OpticalFlowHistory::PairCount] = {"OpticalFlowLuma0",
                                                                             "OpticalFlowLuma1"};
    static constexpr const char* HistogramNames[OpticalFlowHistory::PairCount] = {
        "OpticalFlowHistogram0", "OpticalFlowHistogram1"};
    auto luma = OpenHistoryTexture(graph, history.luma_[write], inputs.size, LumaFormat,
                                   OpticalFlowLevelCount, LumaNames[write]);
    auto nextHistogram = OpenHistoryTexture(graph, history.histogram_[write], histogramSize,
                                            HistogramFormat, 1, HistogramNames[write]);
    auto sceneChange = OpenHistoryTexture(graph, history.sceneChange_, sceneChangeSize,
                                          CounterFormat, 1, "OpticalFlowSceneChange");
    // 이력이 없으면 앞 luma 자리에 이번 luma를 묶는다(luma를 열지 못한 것은 아래에서 먼저 걸린다).
    auto previousLuma = reset ? Result<GraphTexture>::Success(luma ? luma.Value() : GraphTexture{})
                              : ImportHistoryTexture(graph, history.luma_[read],
                                                     OpticalFlowLevelCount, LumaNames[read]);
    auto previousHistogram =
        reset ? CreateFlatHistogram(graph)
              : ImportHistoryTexture(graph, history.histogram_[read], 1, HistogramNames[read]);

    // 프레임 안 텍스처다.
    auto histogram = CreateUpscalerTexture(graph, OpticalFlowHistogramWidth, 1, CounterFormat,
                                           "OpticalFlowHistogram");
    auto divergence = CreateUpscalerTexture(graph, OpticalFlowSceneChangeWidth, 1, CounterFormat,
                                            "OpticalFlowDivergence");
    const uint8 zeroFlow[sizeof(int16) * 2] = {};
    auto noPrediction =
        CreateUpscalerConstantTexture(graph, 1, FlowFormat, zeroFlow, "OpticalFlowNoPrediction");
    for (const Result<GraphTexture>* opened :
         {&luma, &nextHistogram, &sceneChange, &previousLuma, &previousHistogram, &histogram,
          &divergence, &noPrediction}) {
        if (!*opened) {
            // 들일 수 없는 이력은 다시 쓸 수 없으므로 놓는다. 다음 프레임이 처음부터 쌓는다.
            Log::Error(LogRenderer,
                       "Renderer optical flow could not open its textures ({Error}: {Reason}); its "
                       "history restarts",
                       ErrorCodeName(opened->Error()), graph.LastError());
            history.Release();
            return ResultType::Failure(opened->Error());
        }
    }

    auto clears = graph.Arena().TryNew<UpscalerClearList>();
    if (!clears) {
        return ResultType::Failure(clears.Error());
    }

    UpscalerClearList& clearList = *clears.Value();
    const ClearValue zero = ClearValue::Uint(0, 0, 0, 0);
    Result<void> added =
        AddUpscalerClear(graph, clearList, histogram.Value(), OpticalFlowHistogramWidth, 1, zero);
    if (added) {
        added = AddUpscalerClear(graph, clearList, divergence.Value(), OpticalFlowSceneChangeWidth,
                                 1, zero);
    }

    if (added && reset) {
        added = AddUpscalerClear(graph, clearList, sceneChange.Value(), OpticalFlowSceneChangeWidth,
                                 1, zero);
    }

    if (added) {
        added =
            AddUpscalerClearPass(graph, cache, set, ClearPassName, "optical flow", clears.Value());
    }

    if (!added) {
        return ResultType::Failure(added.Error());
    }

    // 단계마다의 luma view다.
    GraphTextureView lumaRead[OpticalFlowLevelCount];
    GraphTextureView previousLumaRead[OpticalFlowLevelCount];
    GraphTextureView lumaWrite[OpticalFlowLevelCount];
    for (uint32 level = 0; level < OpticalFlowLevelCount; ++level) {
        auto current = ReadMip(graph, luma.Value(), level);
        auto previous = ReadMip(graph, previousLuma.Value(), level);
        auto target = UpscalerWriteView(graph, luma.Value(), level);
        if (!current || !previous || !target) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        lumaRead[level] = current.Value();
        previousLumaRead[level] = previous.Value();
        lumaWrite[level] = target.Value();
    }

    const auto add = [&](OpticalFlowPass pass, uint32 level, const void* parameters,
                         ComputeGroupCount groups) noexcept {
        OpticalFlowConstants constants;
        constants.size = {inputs.size.x, inputs.size.y, static_cast<int32>(level),
                          static_cast<int32>(OpticalFlowLevelCount)};
        constants.frame = {frameIndex, inputs.transferFunction, plan.pyramid.x * plan.pyramid.y,
                           0u};
        constants.luminance = {inputs.luminance.x, inputs.luminance.y, 0.0f, 0.0f};
        return passes_[static_cast<uint32>(pass)].Add(
            graph, cache, GraphConstantBuffer{},
            Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)),
            parameters, groups);
    };

    // luma 준비, pyramid, 장면 바뀜이다.
    auto* prepare = graph.AllocateParameters<OpticalFlowPrepareLumaParameters>();
    auto* pyramid = graph.AllocateParameters<OpticalFlowLumaPyramidParameters>();
    auto* count = graph.AllocateParameters<OpticalFlowSceneHistogramParameters>();
    auto* judge = graph.AllocateParameters<OpticalFlowSceneChangeParameters>();
    auto histogramWrite = UpscalerWriteView(graph, histogram.Value());
    auto nextHistogramWrite = UpscalerWriteView(graph, nextHistogram.Value());
    auto divergenceWrite = UpscalerWriteView(graph, divergence.Value());
    auto sceneChangeWrite = UpscalerWriteView(graph, sceneChange.Value());
    if (prepare == nullptr || pyramid == nullptr || count == nullptr || judge == nullptr ||
        !histogramWrite || !nextHistogramWrite || !divergenceWrite || !sceneChangeWrite) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(prepare->opticalFlowColor, inputs.color);
    prepare->opticalFlowLumaTarget.view = lumaWrite[0];
    pyramid->opticalFlowLuma.view = lumaRead[0];
    pyramid->opticalFlowLumaMip1Target.view = lumaWrite[1];
    pyramid->opticalFlowLumaMip2Target.view = lumaWrite[2];
    pyramid->opticalFlowLumaMip3Target.view = lumaWrite[3];
    pyramid->opticalFlowLumaMip4Target.view = lumaWrite[4];
    pyramid->opticalFlowLumaMip5Target.view = lumaWrite[5];
    pyramid->opticalFlowLumaMip6Target.view = lumaWrite[6];
    count->opticalFlowLuma.view = lumaRead[0];
    count->opticalFlowHistogramTarget.view = histogramWrite.Value();
    UpscalerRead(judge->opticalFlowHistogram, histogram.Value());
    UpscalerRead(judge->opticalFlowPreviousHistogram, previousHistogram.Value());
    judge->opticalFlowNextHistogramTarget.view = nextHistogramWrite.Value();
    judge->opticalFlowDivergenceTarget.view = divergenceWrite.Value();
    judge->opticalFlowSceneChangeTarget.view = sceneChangeWrite.Value();

    added = add(OpticalFlowPass::PrepareLuma, 0, prepare, plan.luma);
    if (added) {
        added = add(OpticalFlowPass::LumaPyramid, 0, pyramid, plan.pyramid);
    }

    if (added) {
        added = add(OpticalFlowPass::SceneHistogram, 0, count, plan.histogram);
    }

    if (added) {
        added = add(OpticalFlowPass::SceneChange, 0, judge, plan.sceneChange);
    }

    // 거친 단계에서 고운 단계로 간다.
    GraphTexture prediction = noPrediction.Value();
    GraphTexture flow;
    for (uint32 level = OpticalFlowLevelCount; added && level-- > 0;) {
        const uint32 flowWidth = static_cast<uint32>(plan.flowSize[level].x);
        const uint32 flowHeight = static_cast<uint32>(plan.flowSize[level].y);
        auto searched =
            CreateUpscalerTexture(graph, flowWidth, flowHeight, FlowFormat, "OpticalFlowSearched");
        auto filtered =
            CreateUpscalerTexture(graph, flowWidth, flowHeight, FlowFormat, "OpticalFlowFiltered");
        auto* search = graph.AllocateParameters<OpticalFlowSearchParameters>();
        auto* filter = graph.AllocateParameters<OpticalFlowFilterParameters>();
        if (!searched || !filtered || search == nullptr || filter == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        auto searchedWrite = UpscalerWriteView(graph, searched.Value());
        auto filteredWrite = UpscalerWriteView(graph, filtered.Value());
        if (!searchedWrite || !filteredWrite) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        search->opticalFlowLuma.view = lumaRead[level];
        search->opticalFlowPreviousLuma.view = previousLumaRead[level];
        UpscalerRead(search->opticalFlowPrediction, prediction);
        UpscalerRead(search->opticalFlowSceneChange, sceneChange.Value());
        search->opticalFlowTarget.view = searchedWrite.Value();
        UpscalerRead(filter->opticalFlowUnfiltered, searched.Value());
        filter->opticalFlowTarget.view = filteredWrite.Value();
        added = add(OpticalFlowPass::Search, level, search, plan.search[level]);
        if (added) {
            added = add(OpticalFlowPass::Filter, level, filter, plan.filter[level]);
        }

        flow = filtered.Value();
        if (!added || level == 0) {
            break;
        }

        const IntVec2 nextSize = plan.flowSize[level - 1];
        auto next = CreateUpscalerTexture(graph, static_cast<uint32>(nextSize.x),
                                          static_cast<uint32>(nextSize.y), FlowFormat,
                                          "OpticalFlowPrediction");
        auto* upscale = graph.AllocateParameters<OpticalFlowUpscaleParameters>();
        if (!next || upscale == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        auto nextWrite = UpscalerWriteView(graph, next.Value());
        if (!nextWrite) {
            return ResultType::Failure(nextWrite.Error());
        }

        upscale->opticalFlowLuma.view = lumaRead[level];
        upscale->opticalFlowPreviousLuma.view = previousLumaRead[level];
        UpscalerRead(upscale->opticalFlowFiltered, filtered.Value());
        UpscalerRead(upscale->opticalFlowSceneChange, sceneChange.Value());
        upscale->opticalFlowNextLevelTarget.view = nextWrite.Value();
        added = add(OpticalFlowPass::Upscale, level, upscale, plan.upscale[level]);
        prediction = next.Value();
    }

    if (!added) {
        return ResultType::Failure(added.Error());
    }

    // 다음 프레임이 읽을 것을 내보낸다. 만든 텍스처의 handle은 바로 이력에 넣으므로 중간에 실패해도
    // Release가 모두 반납한다.
    const HistoryBinding exports[] = {
        {&history.luma_[write], luma.Value()},
        {&history.histogram_[write], nextHistogram.Value()},
        {&history.sceneChange_, sceneChange.Value()},
    };
    for (const HistoryBinding& binding : exports) {
        auto handle = graph.ExportTexture(binding.texture, graphics::ResourceAccess::SrvCompute);
        if (!handle) {
            history.Release();
            return ResultType::Failure(handle.Error());
        }

        *binding.handle = handle.Value();
    }

    history.size_ = inputs.size;
    history.transferFunction_ = inputs.transferFunction;
    history.luminance_ = inputs.luminance;
    history.writeIndex_ = read;
    // 셰이더는 처음 몇 프레임인지만 보므로 끝까지 센 뒤에는 멈춘다(넘쳐서 0이 되지 않게).
    history.frameIndex_ = math::Min(frameIndex + 1u, OpticalFlowWarmupFrames);

    OpticalFlowResult result;
    result.flow = flow;
    result.sceneChange = sceneChange.Value();
    result.flowSize = plan.flowSize[0];
    result.frameIndex = frameIndex;
    return ResultType::Success(result);
}

} // namespace rocks::render
