#include <Renderer/FrameInterpolation.h>

#include <Base/InitializerList.h>
#include <Base/TypeTraits.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/FsrUpscalerMath.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/FrameInterpolationShaderParameters.h>
#include <RendererShaders/FrameInterpolationShaderParameters.shaderparams.h>

// 프레임 생성 보간의 host다(Docs/Design/Renderer 57.5절 FG2). FFX1 dispatch와 다른 점은 같은 절
// 개정 823에 있다.
namespace rocks::render {

namespace {

// passes_의 번호다.
enum class InterpolationPass : uint32 {
    Prepare,
    Setup,
    MiddleDepth,
    MotionField,
    MotionPyramid,
    FlowField,
    Disocclusion,
    Blend,
    FillPyramid,
    Fill,
    Visualize
};

TraceScopeName PreparePassName("Renderer.FrameInterpolationPrepare");
TraceScopeName SetupPassName("Renderer.FrameInterpolationSetup");
TraceScopeName MiddleDepthPassName("Renderer.FrameInterpolationMiddleDepth");
TraceScopeName MotionFieldPassName("Renderer.FrameInterpolationMotionField");
TraceScopeName MotionPyramidPassName("Renderer.FrameInterpolationMotionPyramid");
TraceScopeName FlowFieldPassName("Renderer.FrameInterpolationFlowField");
TraceScopeName DisocclusionPassName("Renderer.FrameInterpolationDisocclusion");
TraceScopeName BlendPassName("Renderer.FrameInterpolationBlend");
TraceScopeName FillPyramidPassName("Renderer.FrameInterpolationFillPyramid");
TraceScopeName FillPassName("Renderer.FrameInterpolationFill");
TraceScopeName VisualizePassName("Renderer.FrameInterpolationVisualize");
TraceScopeName InterpolationClearPassName("Renderer.FrameInterpolationClear");
TraceScopeName HistoryCopyPassName("Renderer.FrameInterpolationHistoryCopy");

constexpr graphics::PixelFormat ColorFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::PixelFormat PairFormat = graphics::PixelFormat::RG16Float;
constexpr graphics::PixelFormat DepthFormat = graphics::PixelFormat::R32Float;
constexpr graphics::PixelFormat FrameCounterFormat = graphics::PixelFormat::R32Uint;

// 이력이 직접 갖는 텍스처 수다(장면 층, 프레임 수).
constexpr usize InterpolationHistoryTextures = 2;

// pyramid 한 단계의 이름이다(slot 순서).
constexpr const char* PyramidLevelNames[FrameInterpolationPyramidLevels] = {
    "interpolationPyramidLevel0Target", "interpolationPyramidLevel1Target",
    "interpolationPyramidLevel2Target", "interpolationPyramidLevel3Target",
    "interpolationPyramidLevel4Target", "interpolationPyramidLevel5Target"};

template <typename Parameters>
UpscalerComputePassInfo MakeUnboundPassInfo(const shader::ShaderTypeName& type,
                                            TraceScopeName& name, const char* what) noexcept {
    UpscalerComputePassInfo info;
    info.type = &type;
    info.layout = &shader::ShaderParameterLayoutOf<Parameters>();
    info.rootBytes = sizeof(FrameInterpolationConstants);
    info.name = &name;
    info.what = what;
    return info;
}

// targets는 쓰기 텍스처의 이름이다(slot 순서).
template <typename Parameters, usize Count>
UpscalerComputePassInfo MakeInterpolationPassInfo(const shader::ShaderTypeName& type,
                                                  TraceScopeName& name, const char* what,
                                                  const char* const (&targets)[Count]) noexcept {
    UpscalerComputePassInfo info = MakeUnboundPassInfo<Parameters>(type, name, what);
    for (usize slot = 0; slot < Count; ++slot) {
        info.bindings.writableTextures[slot] = targets[slot];
    }

    return info;
}

template <typename Parameters>
UpscalerComputePassInfo MakePyramidPassInfo(const shader::ShaderTypeName& type,
                                            TraceScopeName& name, const char* what) noexcept {
    return MakeInterpolationPassInfo<Parameters>(type, name, what, PyramidLevelNames);
}

UpscalerComputePassInfo InterpolationPassInfo(InterpolationPass pass) noexcept {
    switch (pass) {
    case InterpolationPass::Prepare:
        return MakeInterpolationPassInfo<FrameInterpolationPrepareParameters>(
            FrameInterpolationPrepareComputeType, PreparePassName, "frame interpolation prepare",
            {"interpolationDilatedMotionTarget", "interpolationDilatedDepthTarget",
             "interpolationPreviousDepthTarget"});
    case InterpolationPass::Setup:
        return MakeInterpolationPassInfo<FrameInterpolationSetupParameters>(
            FrameInterpolationSetupComputeType, SetupPassName, "frame interpolation setup",
            {"interpolationFrameCountTarget"});
    case InterpolationPass::MiddleDepth:
        return MakeInterpolationPassInfo<FrameInterpolationMiddleDepthParameters>(
            FrameInterpolationMiddleDepthComputeType, MiddleDepthPassName,
            "frame interpolation middle depth", {"interpolationMiddleDepthTarget"});
    case InterpolationPass::MotionField:
        return MakeInterpolationPassInfo<FrameInterpolationMotionFieldParameters>(
            FrameInterpolationMotionFieldComputeType, MotionFieldPassName,
            "frame interpolation motion field",
            {"interpolationMotionFieldXTarget", "interpolationMotionFieldYTarget"});
    case InterpolationPass::MotionPyramid:
        return MakePyramidPassInfo<FrameInterpolationMotionPyramidParameters>(
            FrameInterpolationMotionPyramidComputeType, MotionPyramidPassName,
            "frame interpolation motion pyramid");
    case InterpolationPass::FlowField:
        return MakeInterpolationPassInfo<FrameInterpolationFlowFieldParameters>(
            FrameInterpolationFlowFieldComputeType, FlowFieldPassName,
            "frame interpolation optical flow field",
            {"interpolationFlowFieldXTarget", "interpolationFlowFieldYTarget"});
    case InterpolationPass::Disocclusion:
        return MakeInterpolationPassInfo<FrameInterpolationDisocclusionParameters>(
            FrameInterpolationDisocclusionComputeType, DisocclusionPassName,
            "frame interpolation disocclusion", {"interpolationDisocclusionTarget"});
    case InterpolationPass::Blend:
        return MakeInterpolationPassInfo<FrameInterpolationBlendParameters>(
            FrameInterpolationBlendComputeType, BlendPassName, "frame interpolation blend",
            {"interpolationBlendedTarget"});
    case InterpolationPass::FillPyramid:
        return MakePyramidPassInfo<FrameInterpolationFillPyramidParameters>(
            FrameInterpolationFillPyramidComputeType, FillPyramidPassName,
            "frame interpolation fill pyramid");
    case InterpolationPass::Fill:
        return MakeInterpolationPassInfo<FrameInterpolationFillParameters>(
            FrameInterpolationFillComputeType, FillPassName, "frame interpolation fill",
            {"interpolationOutputTarget"});
    case InterpolationPass::Visualize:
        break;
    }

    return MakeInterpolationPassInfo<FrameInterpolationVisualizeParameters>(
        FrameInterpolationVisualizeComputeType, VisualizePassName, "frame interpolation visualize",
        {"interpolationOutputTarget"});
}

ComputeGroupCount SpdGroupsOf(IntVec2 size) noexcept {
    const FsrSpdSetup spd =
        ComputeFsrSpdSetup(0, 0, static_cast<uint32>(size.x), static_cast<uint32>(size.y));
    return ComputeGroupCount{spd.groupsX, spd.groupsY, 1};
}

// source 크기의 그림을 줄이는 pyramid의 계획이다.
FrameInterpolationPyramidPlan MakePyramidPlan(IntVec2 source) noexcept {
    FrameInterpolationPyramidPlan plan;
    plan.size = IntVec2(source.x / 2, source.y / 2);
    plan.levels =
        ComputeFsrSpdSetup(0, 0, static_cast<uint32>(source.x), static_cast<uint32>(source.y)).mips;
    plan.firstLevels = math::Min(plan.levels, FrameInterpolationPyramidLevels);
    plan.first = SpdGroupsOf(source);
    plan.secondLevels = plan.levels - plan.firstLevels;
    if (plan.secondLevels != 0) {
        // 첫 dispatch가 쓴 마지막 단계의 크기다.
        plan.second =
            SpdGroupsOf(IntVec2(math::Max(source.x >> FrameInterpolationPyramidLevels, 1),
                                math::Max(source.y >> FrameInterpolationPyramidLevels, 1)));
    } else {
        plan.second = ComputeGroupCount{0, 0, 0};
    }

    return plan;
}

ComputeGroupCount TilesOf(IntVec2 size) noexcept {
    return GroupCountFor(static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                         FrameInterpolationTileSize, FrameInterpolationTileSize);
}

Result<GraphTexture> CreateTexture(RenderGraph& graph, IntVec2 size, graphics::PixelFormat format,
                                   const char* name, uint32 mips = 1) noexcept {
    return CreateUpscalerTexture(graph, static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                                 format, name, mips);
}

// 앞 프레임의 장면 층을 들이거나(handle이 있음) 새로 만든다. 복사로만 채운다. UAV가 없는
// sRGB 형식도 받으려고 렌더 타깃으로 만든다(Sampled는 pass가 쓸 수 없다).
Result<GraphTexture> OpenSceneColorHistory(RenderGraph& graph, RenderHandle handle, IntVec2 size,
                                           graphics::PixelFormat format) noexcept {
    constexpr const char* Name = "FrameGenerationSceneColor";
    if (!handle.IsNull()) {
        return graph.ImportTexture(handle, Name);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    desc.sampler = UpscalerLinearClampSampler();
    return graph.CreateTexture(desc, Name);
}

// 이력을 비운 뒤의 프레임 수를 들이거나 새로 만든다.
Result<GraphTexture> OpenFrameCountHistory(RenderGraph& graph, RenderHandle handle) noexcept {
    constexpr const char* Name = "FrameGenerationFrameCount";
    return handle.IsNull() ? CreateTexture(graph, IntVec2(1, 1), FrameCounterFormat, Name)
                           : graph.ImportTexture(handle, Name);
}

// 앞에서 0으로 지우는 R32Uint 텍스처다(InterlockedMax로 쓴다).
Result<GraphTexture> CreateClearedTexture(RenderGraph& graph, UpscalerClearList& clears,
                                          IntVec2 size, const char* name) noexcept {
    auto texture = CreateTexture(graph, size, FrameCounterFormat, name);
    if (!texture) {
        return texture;
    }

    auto added = AddUpscalerClear(graph, clears, texture.Value(), static_cast<uint32>(size.x),
                                  static_cast<uint32>(size.y), ClearValue::Uint(0, 0, 0, 0));
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return texture;
}

// 읽을 것이 없는 자리에 묶는 1×1 값 0이다.
Result<GraphTexture> CreateInterpolationZero(RenderGraph& graph) noexcept {
    const uint8 zero[sizeof(uint16) * 4] = {};
    return CreateUpscalerConstantTexture(graph, 1, ColorFormat, zero, "FrameInterpolationZero");
}

// 쓰기 view를 만들어 파라미터에 넣는다.
template <typename Descriptor>
Result<void> BindTarget(RenderGraph& graph, GraphTextureUavParameter<Descriptor>& out,
                        GraphTexture texture, uint32 mip = 0) noexcept {
    auto view = UpscalerWriteView(graph, texture, mip);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    out.view = view.Value();
    return Result<void>::Success();
}

// dispatch 하나가 쓰는 여섯 단계를 묶는다. 만들지 않는 단계의 자리에는 아무도 읽지 않는 1×1을 둔다.
template <typename Parameters>
Result<void> BindPyramidTargets(RenderGraph& graph, Parameters& parameters, GraphTexture pyramid,
                                uint32 firstLevel, uint32 levels) noexcept {
    decltype(&parameters.interpolationPyramidLevel0Target) const targets[] = {
        &parameters.interpolationPyramidLevel0Target, &parameters.interpolationPyramidLevel1Target,
        &parameters.interpolationPyramidLevel2Target, &parameters.interpolationPyramidLevel3Target,
        &parameters.interpolationPyramidLevel4Target, &parameters.interpolationPyramidLevel5Target};
    for (uint32 index = 0; index < FrameInterpolationPyramidLevels; ++index) {
        GraphTexture texture = pyramid;
        uint32 mip = firstLevel + index;
        if (index >= levels) {
            auto unused =
                CreateTexture(graph, IntVec2(1, 1), ColorFormat, "FrameInterpolationUnusedLevel");
            if (!unused) {
                return Result<void>::Failure(unused.Error());
            }

            texture = unused.Value();
            mip = 0;
        }

        if (auto bound = BindTarget(graph, *targets[index], texture, mip); !bound) {
            return bound;
        }
    }

    return Result<void>::Success();
}

bool FitsInside(IntVec2 origin, IntVec2 size, IntVec2 extent) noexcept {
    return origin.x >= 0 && origin.y >= 0 && size.x > 0 && size.y > 0 &&
           size.x <= extent.x - origin.x && size.y <= extent.y - origin.y;
}

// optical flow가 보는 값(창 크기, 전달 함수, 휘도)은 거기서 검사한다.
bool IsValidInterpolationInput(const FrameInterpolationInputs& inputs) noexcept {
    if (inputs.sceneColor.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr) {
        Log::Error(LogRenderer, "Renderer frame interpolation needs the scene layer, the scene "
                                "depth and the engine shaders");
        return false;
    }

    if (inputs.sceneColorFormat != ColorFormat &&
        inputs.sceneColorFormat != RendererDisplayFormat) {
        Log::Error(LogRenderer,
                   "Renderer frame interpolation needs an RGBA8UnormSrgb or RGBA16Float scene "
                   "layer (got format {Format})",
                   static_cast<uint32>(inputs.sceneColorFormat));
        return false;
    }

    if (!FitsInside(inputs.sceneRectMin, inputs.sceneRectSize, inputs.windowSize)) {
        Log::Error(LogRenderer,
                   "Renderer frame interpolation needs a scene rectangle inside the window (got "
                   "{X}, {Y}, {Width}x{Height})",
                   inputs.sceneRectMin.x, inputs.sceneRectMin.y, inputs.sceneRectSize.x,
                   inputs.sceneRectSize.y);
        return false;
    }

    // 부정형 비교라 NaN도 걸린다.
    if (!(inputs.nearPlane > 0.0f && inputs.tanHalfFov.x > 0.0f && inputs.tanHalfFov.y > 0.0f) ||
        inputs.viewRectMin.x < 0 || inputs.viewRectMin.y < 0) {
        Log::Error(LogRenderer, "Renderer frame interpolation needs a perspective view: a near "
                                "plane, a field of view and a view rectangle");
        return false;
    }

    return true;
}

} // namespace

Result<FrameInterpolationPlan> MakeFrameInterpolationPlan(IntVec2 renderSize,
                                                          IntVec2 windowSize) noexcept {
    if (renderSize.x < FrameInterpolationMinimumRenderSize ||
        renderSize.y < FrameInterpolationMinimumRenderSize ||
        windowSize.x < OpticalFlowMinimumSize || windowSize.y < OpticalFlowMinimumSize) {
        return Result<FrameInterpolationPlan>::Failure(ErrorCode::InvalidArgument);
    }

    constexpr int32 Block = static_cast<int32>(OpticalFlowBlockSize);
    FrameInterpolationPlan plan;
    plan.flowSize = IntVec2(windowSize.x / Block, windowSize.y / Block);
    plan.render = TilesOf(renderSize);
    plan.window = TilesOf(windowSize);
    plan.flow = TilesOf(plan.flowSize);
    plan.motionPyramid = MakePyramidPlan(renderSize);
    plan.fillPyramid = MakePyramidPlan(windowSize);
    return Result<FrameInterpolationPlan>::Success(plan);
}

FrameGenerationHistory::FrameGenerationHistory(Allocator& allocator) noexcept
    : flow_(allocator), retired_(allocator) {
}

FrameGenerationHistory::~FrameGenerationHistory() {
    ROCKS_ASSERT(IsEmpty() && retired_.Size() == 0);
}

void FrameGenerationHistory::Release() noexcept {
    flow_.Release();
    for (RenderHandle* handle : {&sceneColor_, &frameCount_}) {
        if (!handle->IsNull()) {
            // AddPasses가 텍스처를 만들기 앞에서 자리를 잡아 두었으므로 실패하지 않는다.
            [[maybe_unused]] const bool added = static_cast<bool>(retired_.TryPushBack(*handle));
            ROCKS_ASSERT(added);
            *handle = RenderHandle{};
        }
    }

    windowSize_ = IntVec2();
}

void FrameGenerationHistory::TakeRetiredHandles(Array<RenderHandle>& retired) noexcept {
    flow_.TakeRetiredHandles(retired);
    usize taken = 0;
    while (taken < retired_.Size() && retired.TryPushBack(retired_[taken])) {
        ++taken;
    }

    if (taken != 0) {
        (void)retired_.TryRemoveAt(0, taken);
    }
}

bool FrameGenerationHistory::IsEmpty() const noexcept {
    return flow_.IsEmpty() && sceneColor_.IsNull() && frameCount_.IsNull();
}

FrameInterpolation::FrameInterpolation(Allocator& allocator) noexcept
    : allocator_(&allocator), opticalFlow_(allocator), inputPasses_(allocator) {
}

FrameInterpolation::~FrameInterpolation() = default;

bool FrameInterpolation::IsSupported(const graphics::DeviceCaps& caps,
                                     const ShaderSet& engineShaders) noexcept {
    return OpticalFlow::IsSupported(caps, engineShaders) &&
           static_cast<bool>(engineShaders.FindEntry(FrameInterpolationBlendComputeType.hash));
}

void FrameInterpolation::Reset() noexcept {
    opticalFlow_.Reset();
    inputPasses_.Reset();
    for (UpscalerComputePass& pass : passes_) {
        pass.Reset();
    }

    set_ = nullptr;
    epoch_ = 0;
}

Result<void> FrameInterpolation::OpenShaders(ShaderSet& set) noexcept {
    if (set_ == &set && epoch_ == set.Epoch()) {
        return Result<void>::Success();
    }

    Reset();
    for (uint32 index = 0; index < PassCount; ++index) {
        const UpscalerComputePassInfo info =
            InterpolationPassInfo(static_cast<InterpolationPass>(index));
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

Result<GraphTexture> FrameInterpolation::AddInterpolation(RenderGraph& graph, PipelineCache& cache,
                                                          const FrameInterpolationInputs& inputs,
                                                          const FrameInterpolationPlan& plan,
                                                          const OpticalFlowResult& flow,
                                                          GraphTexture previousColor,
                                                          GraphTexture frameCount) noexcept {
    using ResultType = Result<GraphTexture>;
    ShaderSet& set = *inputs.engineShaders;
    UpscalerInputPasses::MotionInputs motionInputs;
    motionInputs.depth = inputs.depth;
    motionInputs.velocity = inputs.velocity;
    motionInputs.rectMin = inputs.viewRectMin;
    motionInputs.renderSize = inputs.renderSize;
    motionInputs.textureSize = inputs.renderSize;
    motionInputs.clipToPrevClip = inputs.clipToPrevClip;
    auto motion = inputPasses_.AddMotion(graph, cache, set, motionInputs);
    if (!motion) {
        return motion;
    }

    auto clears = graph.Arena().TryNew<UpscalerClearList>();
    if (!clears) {
        return ResultType::Failure(clears.Error());
    }

    // 렌더 크기의 텍스처는 이번 렌더 크기로 만든다(FFX1은 최대 크기의 왼쪽 위를 쓴다).
    UpscalerClearList& clearList = *clears.Value();
    const IntVec2 render = inputs.renderSize;
    const FrameInterpolationPyramidPlan& motionPlan = plan.motionPyramid;
    const FrameInterpolationPyramidPlan& fillPlan = plan.fillPyramid;
    auto dilatedMotion = CreateTexture(graph, render, PairFormat, "FrameInterpolationMotion");
    auto dilatedDepth = CreateTexture(graph, render, DepthFormat, "FrameInterpolationDepth");
    auto previousDepth =
        CreateClearedTexture(graph, clearList, render, "FrameInterpolationPreviousDepth");
    auto middleDepth =
        CreateClearedTexture(graph, clearList, render, "FrameInterpolationMiddleDepth");
    auto motionX = CreateClearedTexture(graph, clearList, render, "FrameInterpolationMotionX");
    auto motionY = CreateClearedTexture(graph, clearList, render, "FrameInterpolationMotionY");
    auto flowX = CreateClearedTexture(graph, clearList, plan.flowSize, "FrameInterpolationFlowX");
    auto flowY = CreateClearedTexture(graph, clearList, plan.flowSize, "FrameInterpolationFlowY");
    auto mask = CreateTexture(graph, render, PairFormat, "FrameInterpolationDisocclusion");
    auto motionPyramid = CreateTexture(graph, motionPlan.size, ColorFormat,
                                       "FrameInterpolationMotionPyramid", motionPlan.levels);
    auto output =
        CreateTexture(graph, inputs.windowSize, ColorFormat, "FrameInterpolationSceneColor");
    auto zero = CreateInterpolationZero(graph);
    for (const ResultType* created :
         {&dilatedMotion, &dilatedDepth, &previousDepth, &middleDepth, &motionX, &motionY, &flowX,
          &flowY, &mask, &motionPyramid, &output, &zero}) {
        if (!*created) {
            return ResultType::Failure(created->Error());
        }
    }

    if (auto cleared = AddUpscalerClearPass(graph, cache, set, InterpolationClearPassName,
                                            "frame interpolation", clears.Value());
        !cleared) {
        return ResultType::Failure(cleared.Error());
    }

    const bool lens = !inputs.lensDistortionLut.IsNull();
    const GraphTexture lensLut = lens ? inputs.lensDistortionLut : zero.Value();
    FrameInterpolationConstants constants;
    constants.sizes = {render.x, render.y, inputs.windowSize.x, inputs.windowSize.y};
    constants.sceneRect = {inputs.sceneRectMin.x, inputs.sceneRectMin.y, inputs.sceneRectSize.x,
                           inputs.sceneRectSize.y};
    constants.source = {inputs.viewRectMin.x, inputs.viewRectMin.y, 0, 0};
    constants.options = {inputs.transferFunction, lens ? 1u : 0u, 0u,
                         static_cast<uint32>(inputs.view)};
    const Vec4 depth =
        FsrDeviceToViewDepth(inputs.nearPlane * FsrViewSpaceToMeters, inputs.tanHalfFov);
    constants.deviceToViewDepth = {depth.x, depth.y, depth.z, depth.w};
    constants.lens = {inputs.tanHalfFov.x, inputs.luminance.x, inputs.luminance.y, 0.0f};
    const auto addWith = [&](InterpolationPass pass, const FrameInterpolationConstants& root,
                             const void* parameters, ComputeGroupCount groups) noexcept {
        return passes_[static_cast<uint32>(pass)].Add(
            graph, cache, GraphConstantBuffer{},
            Span<const uint8>(reinterpret_cast<const uint8*>(&root), sizeof(root)), parameters,
            groups);
    };
    const auto add = [&](InterpolationPass pass, const void* parameters,
                         ComputeGroupCount groups) noexcept {
        return addWith(pass, constants, parameters, groups);
    };

    // pyramid 하나를 한 번이나 두 번에 만든다. fillSource는 파라미터에 원본을 넣는다.
    const auto addPyramid = [&](auto* typed, InterpolationPass pass, GraphTexture pyramid,
                                const FrameInterpolationPyramidPlan& pyramidPlan,
                                auto fillSource) noexcept -> Result<void> {
        using Parameters = RemovePointerT<decltype(typed)>;
        for (uint32 step = 0; step < 2; ++step) {
            const bool second = step != 0;
            const uint32 levels = second ? pyramidPlan.secondLevels : pyramidPlan.firstLevels;
            if (levels == 0) {
                break;
            }

            auto* parameters = graph.AllocateParameters<Parameters>();
            if (parameters == nullptr) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            // 둘째 dispatch는 첫째가 쓴 마지막 단계를 읽는다.
            graphics::TextureViewDesc sourceDesc;
            sourceDesc.firstMip = second ? FrameInterpolationPyramidLevels - 1 : 0;
            sourceDesc.mipCount = 1;
            auto source = graph.CreateTextureView(second ? pyramid : zero.Value(), sourceDesc);
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            fillSource(*parameters);
            parameters->interpolationPyramidSource.view = source.Value();
            parameters->interpolationPyramidSource.sampler =
                SamplerOverride::Of(UpscalerLinearClampSampler());
            if (auto bound =
                    BindPyramidTargets(graph, *parameters, pyramid,
                                       second ? FrameInterpolationPyramidLevels : 0, levels);
                !bound) {
                return bound;
            }

            const ComputeGroupCount groups = second ? pyramidPlan.second : pyramidPlan.first;
            FrameInterpolationConstants root = constants;
            root.source.z = static_cast<int32>(levels);
            root.source.w = static_cast<int32>(groups.x * groups.y);
            root.options.z = second ? 1u : 0u;
            if (auto added = addWith(pass, root, parameters, groups); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };

    auto* prepare = graph.AllocateParameters<FrameInterpolationPrepareParameters>();
    auto* setup = graph.AllocateParameters<FrameInterpolationSetupParameters>();
    auto* middle = graph.AllocateParameters<FrameInterpolationMiddleDepthParameters>();
    auto* field = graph.AllocateParameters<FrameInterpolationMotionFieldParameters>();
    auto* flowField = graph.AllocateParameters<FrameInterpolationFlowFieldParameters>();
    auto* disocclusion = graph.AllocateParameters<FrameInterpolationDisocclusionParameters>();
    if (prepare == nullptr || setup == nullptr || middle == nullptr || field == nullptr ||
        flowField == nullptr || disocclusion == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(prepare->interpolationSceneDepth, inputs.depth);
    UpscalerRead(prepare->interpolationMotion, motion.Value());
    UpscalerRead(setup->interpolationSceneChange, flow.sceneChange);
    UpscalerRead(middle->interpolationDilatedDepth, dilatedDepth.Value());
    UpscalerRead(middle->interpolationDilatedMotion, dilatedMotion.Value());
    UpscalerRead(middle->interpolationLensLut, lensLut);
    UpscalerRead(field->interpolationPreviousColor, previousColor);
    UpscalerRead(field->interpolationCurrentColor, inputs.sceneColor);
    UpscalerRead(field->interpolationDilatedDepth, dilatedDepth.Value());
    UpscalerRead(field->interpolationDilatedMotion, dilatedMotion.Value());
    UpscalerRead(field->interpolationLensLut, lensLut);
    UpscalerRead(flowField->interpolationFlow, flow.flow);
    UpscalerRead(flowField->interpolationPreviousColor, previousColor);
    UpscalerRead(flowField->interpolationCurrentColor, inputs.sceneColor);
    UpscalerRead(disocclusion->interpolationDilatedDepth, dilatedDepth.Value());
    UpscalerRead(disocclusion->interpolationPreviousDepth, previousDepth.Value());
    UpscalerRead(disocclusion->interpolationMiddleDepth, middleDepth.Value());
    UpscalerRead(disocclusion->interpolationLensLut, lensLut);
    UpscalerRead(disocclusion->interpolationMotionFieldX, motionX.Value());
    UpscalerRead(disocclusion->interpolationMotionFieldY, motionY.Value());
    UpscalerRead(disocclusion->interpolationPyramid, motionPyramid.Value());
    for (const Result<void>& bound :
         {BindTarget(graph, prepare->interpolationDilatedMotionTarget, dilatedMotion.Value()),
          BindTarget(graph, prepare->interpolationDilatedDepthTarget, dilatedDepth.Value()),
          BindTarget(graph, prepare->interpolationPreviousDepthTarget, previousDepth.Value()),
          BindTarget(graph, setup->interpolationFrameCountTarget, frameCount),
          BindTarget(graph, middle->interpolationMiddleDepthTarget, middleDepth.Value()),
          BindTarget(graph, field->interpolationMotionFieldXTarget, motionX.Value()),
          BindTarget(graph, field->interpolationMotionFieldYTarget, motionY.Value()),
          BindTarget(graph, flowField->interpolationFlowFieldXTarget, flowX.Value()),
          BindTarget(graph, flowField->interpolationFlowFieldYTarget, flowY.Value()),
          BindTarget(graph, disocclusion->interpolationDisocclusionTarget, mask.Value())}) {
        if (!bound) {
            return ResultType::Failure(bound.Error());
        }
    }

    // dispatch 순서는 FFX1과 같다.
    Result<void> added = add(InterpolationPass::Prepare, prepare, plan.render);
    if (added) {
        added = add(InterpolationPass::Setup, setup, ComputeGroupCount{1, 1, 1});
    }

    if (added) {
        added = add(InterpolationPass::MiddleDepth, middle, plan.render);
    }

    if (added) {
        added = add(InterpolationPass::MotionField, field, plan.render);
    }

    if (added) {
        added = addPyramid(static_cast<FrameInterpolationMotionPyramidParameters*>(nullptr),
                           InterpolationPass::MotionPyramid, motionPyramid.Value(), motionPlan,
                           [&](FrameInterpolationMotionPyramidParameters& parameters) noexcept {
                               UpscalerRead(parameters.interpolationMotionFieldX, motionX.Value());
                               UpscalerRead(parameters.interpolationMotionFieldY, motionY.Value());
                           });
    }

    if (added) {
        added = add(InterpolationPass::FlowField, flowField, plan.flow);
    }

    if (added) {
        added = add(InterpolationPass::Disocclusion, disocclusion, plan.render);
    }

    if (added && inputs.view != FrameInterpolationView::Scene) {
        auto* visualize = graph.AllocateParameters<FrameInterpolationVisualizeParameters>();
        if (visualize == nullptr) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        UpscalerRead(visualize->interpolationCurrentColor, inputs.sceneColor);
        UpscalerRead(visualize->interpolationMotionFieldX, motionX.Value());
        UpscalerRead(visualize->interpolationMotionFieldY, motionY.Value());
        UpscalerRead(visualize->interpolationPyramid, motionPyramid.Value());
        UpscalerRead(visualize->interpolationDisocclusion, mask.Value());
        added = BindTarget(graph, visualize->interpolationOutputTarget, output.Value());
        if (added) {
            added = add(InterpolationPass::Visualize, visualize, plan.window);
        }

        if (!added) {
            return ResultType::Failure(added.Error());
        }

        return output;
    }

    if (!added) {
        return ResultType::Failure(added.Error());
    }

    auto blended =
        CreateTexture(graph, inputs.windowSize, ColorFormat, "FrameInterpolationBlended");
    auto fillPyramid = CreateTexture(graph, fillPlan.size, ColorFormat,
                                     "FrameInterpolationFillPyramid", fillPlan.levels);
    auto* blend = graph.AllocateParameters<FrameInterpolationBlendParameters>();
    auto* fill = graph.AllocateParameters<FrameInterpolationFillParameters>();
    for (const Result<GraphTexture>* created : {&blended, &fillPyramid}) {
        if (!*created) {
            return ResultType::Failure(created->Error());
        }
    }

    if (blend == nullptr || fill == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(blend->interpolationPreviousColor, previousColor);
    UpscalerRead(blend->interpolationCurrentColor, inputs.sceneColor);
    UpscalerRead(blend->interpolationMotionFieldX, motionX.Value());
    UpscalerRead(blend->interpolationMotionFieldY, motionY.Value());
    UpscalerRead(blend->interpolationPyramid, motionPyramid.Value());
    UpscalerRead(blend->interpolationFlowFieldX, flowX.Value());
    UpscalerRead(blend->interpolationFlowFieldY, flowY.Value());
    UpscalerRead(blend->interpolationDisocclusion, mask.Value());
    UpscalerRead(blend->interpolationFrameCount, frameCount);
    UpscalerRead(fill->interpolationBlended, blended.Value());
    UpscalerRead(fill->interpolationPreviousColor, previousColor);
    UpscalerRead(fill->interpolationCurrentColor, inputs.sceneColor);
    UpscalerRead(fill->interpolationPyramid, fillPyramid.Value());
    added = BindTarget(graph, blend->interpolationBlendedTarget, blended.Value());
    if (added) {
        added = BindTarget(graph, fill->interpolationOutputTarget, output.Value());
    }

    if (added) {
        added = add(InterpolationPass::Blend, blend, plan.window);
    }

    if (added) {
        added = addPyramid(static_cast<FrameInterpolationFillPyramidParameters*>(nullptr),
                           InterpolationPass::FillPyramid, fillPyramid.Value(), fillPlan,
                           [&](FrameInterpolationFillPyramidParameters& parameters) noexcept {
                               UpscalerRead(parameters.interpolationBlended, blended.Value());
                           });
    }

    if (added) {
        added = add(InterpolationPass::Fill, fill, plan.window);
    }

    if (!added) {
        return ResultType::Failure(added.Error());
    }

    return output;
}

Result<FrameInterpolationResult>
FrameInterpolation::AddPasses(RenderGraph& graph, PipelineCache& cache,
                              FrameGenerationHistory& history,
                              const FrameInterpolationInputs& inputs) noexcept {
    using ResultType = Result<FrameInterpolationResult>;
    if (!IsValidInterpolationInput(inputs)) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto planned = MakeFrameInterpolationPlan(inputs.renderSize, inputs.windowSize);
    if (!planned) {
        Log::Error(LogRenderer,
                   "Renderer frame interpolation needs a window of at least {Minimum} pixels and a "
                   "view of at least {MinimumView} pixels on each side (got {Width}x{Height} and "
                   "{ViewWidth}x{ViewHeight})",
                   OpticalFlowMinimumSize, FrameInterpolationMinimumRenderSize, inputs.windowSize.x,
                   inputs.windowSize.y, inputs.renderSize.x, inputs.renderSize.y);
        return ResultType::Failure(planned.Error());
    }

    if (auto opened = OpenShaders(*inputs.engineShaders); !opened) {
        return ResultType::Failure(opened.Error());
    }

    // 지금 가진 텍스처와 이번에 만들 텍스처를 모두 반납할 자리다. 그래서 Release는 실패하지 않는다.
    if (auto reserved =
            history.retired_.TryReserve(history.retired_.Size() + 2 * InterpolationHistoryTextures);
        !reserved) {
        return ResultType::Failure(reserved.Error());
    }

    if (history.windowSize_ != inputs.windowSize ||
        history.sceneColorFormat_ != inputs.sceneColorFormat) {
        history.Release();
    }

    const bool lens = !inputs.lensDistortionLut.IsNull();
    const bool reset = inputs.reset || history.sceneColor_.IsNull() ||
                       history.sceneRectMin_ != inputs.sceneRectMin ||
                       history.sceneRectSize_ != inputs.sceneRectSize ||
                       history.transferFunction_ != inputs.transferFunction ||
                       (inputs.transferFunction == OpticalFlowTransferScRgb &&
                        history.luminance_ != inputs.luminance) ||
                       history.lensDistortion_ != lens;
    OpticalFlowInputs flowInputs;
    flowInputs.color = inputs.sceneColor;
    flowInputs.size = inputs.windowSize;
    flowInputs.transferFunction = inputs.transferFunction;
    flowInputs.luminance = inputs.luminance;
    flowInputs.reset = reset;
    flowInputs.engineShaders = inputs.engineShaders;
    auto flow = opticalFlow_.AddPasses(graph, cache, history.flow_, flowInputs);
    if (!flow) {
        // optical flow가 자기 이력을 놓았으면 장면 층도 놓는다. 두 이력의 프레임이 어긋나지 않는다.
        if (history.flow_.IsEmpty()) {
            history.Release();
        }

        return ResultType::Failure(flow.Error());
    }

    auto added =
        AddHistoryPasses(graph, cache, history, inputs, planned.Value(), flow.Value(), reset);
    if (!added) {
        // optical flow의 이력은 이미 실행하지 않을 그래프의 텍스처를 가리킨다. 다음 프레임이
        // 처음부터 쌓는다.
        Log::Error(LogRenderer,
                   "Renderer frame interpolation could not add its passes ({Error}: {Reason}); its "
                   "history restarts",
                   ErrorCodeName(added.Error()), graph.LastError());
        history.Release();
        return added;
    }

    history.windowSize_ = inputs.windowSize;
    history.sceneRectMin_ = inputs.sceneRectMin;
    history.sceneRectSize_ = inputs.sceneRectSize;
    history.transferFunction_ = inputs.transferFunction;
    history.luminance_ = inputs.luminance;
    history.sceneColorFormat_ = inputs.sceneColorFormat;
    history.lensDistortion_ = lens;
    return added;
}

Result<FrameInterpolationResult> FrameInterpolation::AddHistoryPasses(
    RenderGraph& graph, PipelineCache& cache, FrameGenerationHistory& history,
    const FrameInterpolationInputs& inputs, const FrameInterpolationPlan& plan,
    const OpticalFlowResult& flow, bool reset) noexcept {
    using ResultType = Result<FrameInterpolationResult>;
    auto previousColor = OpenSceneColorHistory(graph, history.sceneColor_, inputs.windowSize,
                                               inputs.sceneColorFormat);
    auto frameCount = OpenFrameCountHistory(graph, history.frameCount_);
    if (!previousColor || !frameCount) {
        return ResultType::Failure(previousColor ? frameCount.Error() : previousColor.Error());
    }

    FrameInterpolationResult result;
    result.flow = flow;
    if (reset) {
        auto clears = graph.Arena().TryNew<UpscalerClearList>();
        Result<void> added = clears ? AddUpscalerClear(graph, *clears.Value(), frameCount.Value(),
                                                       1, 1, ClearValue::Uint(0, 0, 0, 0))
                                    : Result<void>::Failure(clears.Error());
        if (added) {
            added = AddUpscalerClearPass(graph, cache, *inputs.engineShaders,
                                         InterpolationClearPassName, "frame interpolation",
                                         clears.Value());
        }

        if (!added) {
            return ResultType::Failure(added.Error());
        }
    } else {
        auto generated = AddInterpolation(graph, cache, inputs, plan, flow, previousColor.Value(),
                                          frameCount.Value());
        if (!generated) {
            return ResultType::Failure(generated.Error());
        }

        result.color = generated.Value();
    }

    // 앞 장면 층을 다 읽은 뒤에 이번 것을 덮어쓴다. 호출자의 텍스처는 그대로 내보낼 수 없다.
    const GraphTexture source = inputs.sceneColor;
    const GraphTexture target = previousColor.Value();
    GraphPassAccesses copyAccesses(graph);
    copyAccesses.Texture(source, graphics::ResourceAccess::CopySource)
        .Texture(target, graphics::ResourceAccess::CopyDestination);
    if (auto added = graph.AddPass(
            HistoryCopyPassName, GraphPassKind::Copy, GraphPassFlags::None, copyAccesses,
            [source, target](GraphPassContext& pass) noexcept {
                auto copied =
                    pass.Commands().CopyTexture(pass.Texture(target), pass.Texture(source));
                if (!copied) {
                    Log::Error(LogRenderer,
                               "Renderer frame interpolation could not keep the scene layer for "
                               "the next frame: {Error}",
                               ErrorCodeName(copied.Error()));
                }
            });
        !added) {
        return ResultType::Failure(added.Error());
    }

    // 만든 텍스처의 handle은 바로 이력에 넣으므로 중간에 실패해도 Release가 모두 반납한다.
    auto colorHandle = graph.ExportTexture(target, graphics::ResourceAccess::SrvCompute);
    if (!colorHandle) {
        return ResultType::Failure(colorHandle.Error());
    }

    history.sceneColor_ = colorHandle.Value();
    auto countHandle =
        graph.ExportTexture(frameCount.Value(), graphics::ResourceAccess::UavCompute);
    if (!countHandle) {
        return ResultType::Failure(countHandle.Error());
    }

    history.frameCount_ = countHandle.Value();
    return ResultType::Success(result);
}

} // namespace rocks::render
