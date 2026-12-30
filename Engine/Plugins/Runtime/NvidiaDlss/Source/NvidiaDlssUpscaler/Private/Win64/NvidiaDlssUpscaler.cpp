#include "NvidiaDlssUpscaler.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/ViewResolution.h>

#include "NvidiaDlssLog.h"
#include "NvidiaDlssVersion.h"

// DLSS Super Resolution 어댑터다(Docs/Design/Renderer 50.7절 UP3d).
namespace rocks::dlss {

namespace {

TraceScopeName DlssEvaluatePassName("Renderer.DlssEvaluate");

// DLSS 품질 모드 범위다(UltraPerformance 1/3 — DLAA 1). render 크기는 비율을 반올림한 값이라 축마다
// 1픽셀 모자랄 수 있다(DlssMinFractionDivisor — 출력 ÷ render의 최대).
constexpr float DlssMinFraction = 1.0f / 3.0f;
constexpr float DlssMaxFraction = 1.0f;
constexpr int32 DlssMinFractionDivisor = 3;
// 출력은 렌더러 장면 색 형식이다(RendererSceneColorFormat — FSR과 같다).
constexpr graphics::PixelFormat DlssOutputFormat = graphics::PixelFormat::RGBA16Float;
// 기능 flag(50.7절 UP3d): HDR 입력, render 크기 motion, jitter 뺀 motion(MVJittered 끔), 역 Z.
// 노출 텍스처를 주므로 AutoExposure는 끈다.
constexpr int32 DlssFeatureFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR |
                                   NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
                                   NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
// 단일 GPU node mask다.
constexpr unsigned int DlssNodeMask = 1;
constexpr float MillisecondsPerSecond = 1000.0f;
// 최적 render 크기와 이만큼 넘게 다르면 Warning이다(픽셀).
constexpr int32 DlssOptimalSizeTolerance = 1;

// 렌더러 품질 모드의 NGX 품질 값이다(50.7절 UP3d 구현 메모).
NVSDK_NGX_PerfQuality_Value DlssQualityOf(render::UpscalerQualityMode mode) noexcept {
    switch (mode) {
    case render::UpscalerQualityMode::NativeAA:
        return NVSDK_NGX_PerfQuality_Value_DLAA;
    case render::UpscalerQualityMode::Balanced:
        return NVSDK_NGX_PerfQuality_Value_Balanced;
    case render::UpscalerQualityMode::Performance:
        return NVSDK_NGX_PerfQuality_Value_MaxPerf;
    case render::UpscalerQualityMode::UltraPerformance:
        return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
    case render::UpscalerQualityMode::Custom:
    case render::UpscalerQualityMode::Quality:
        break;
    }

    return NVSDK_NGX_PerfQuality_Value_MaxQuality;
}

// 모델의 NGX preset이다(50.8a절).
unsigned int DlssPresetOf(render::DlssModel model) noexcept {
    switch (model) {
    case render::DlssModel::K:
        return NVSDK_NGX_DLSS_Hint_Render_Preset_K;
    case render::DlssModel::L:
        return NVSDK_NGX_DLSS_Hint_Render_Preset_L;
    case render::DlssModel::M:
        return NVSDK_NGX_DLSS_Hint_Render_Preset_M;
    case render::DlssModel::Auto:
        break;
    }

    return NVSDK_NGX_DLSS_Hint_Render_Preset_Default;
}

const char* DlssModelName(render::DlssModel model) noexcept {
    switch (model) {
    case render::DlssModel::K:
        return "K";
    case render::DlssModel::L:
        return "L";
    case render::DlssModel::M:
        return "M";
    case render::DlssModel::Auto:
        break;
    }

    return "Auto";
}

// 다음에 만들 feature의 모델을 parameters에 넣는다. 품질 모드마다 칸이 따로다. 객체가 값을
// 간직하므로 Auto도 넣어 앞의 모델을 지운다.
void SetDlssModel(NVSDK_NGX_Parameter& parameters, render::DlssModel model) noexcept {
    constexpr const char* Hints[] = {NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA,
                                     NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
                                     NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced,
                                     NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,
                                     NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance};
    for (const char* const hint : Hints) {
        NVSDK_NGX_Parameter_SetUI(&parameters, hint, DlssPresetOf(model));
    }
}

const char* NativeApiName(graphics::NativeApi api) noexcept {
    switch (api) {
    case graphics::NativeApi::D3D11:
        return "D3D11";
    case graphics::NativeApi::D3D12:
        return "D3D12";
    case graphics::NativeApi::Vulkan:
        return "Vulkan";
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        break;
    }

    return "None";
}

// native 텍스처의 Vulkan NGX 자원이다(depth는 depth aspect).
NVSDK_NGX_Resource_VK VulkanResource(const graphics::NativeTexture& texture, bool depth,
                                     bool readWrite) noexcept {
    VkImageSubresourceRange range{};
    range.aspectMask = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    range.baseMipLevel = texture.firstMip;
    range.levelCount = texture.mipCount;
    range.baseArrayLayer = texture.firstSlice;
    range.layerCount = texture.sliceCount;
    return NVSDK_NGX_Create_ImageView_Resource_VK(
        static_cast<VkImageView>(texture.view), static_cast<VkImage>(texture.resource), range,
        static_cast<VkFormat>(texture.format), texture.width, texture.height, readWrite);
}

// API마다 같은 평가 값이다(jitter·부분 사각형·motion 배율·노출 — 50.7절 UP3d 평가).
template <typename Params, typename Values>
void FillEvaluation(Params& params, const Values& values) noexcept {
    const NVSDK_NGX_Coordinates rect{static_cast<unsigned int>(values.colorRectMin.x),
                                     static_cast<unsigned int>(values.colorRectMin.y)};
    const NVSDK_NGX_Coordinates origin{0u, 0u};
    params.InJitterOffsetX = values.jitter.x;
    params.InJitterOffsetY = values.jitter.y;
    params.InRenderSubrectDimensions = {static_cast<unsigned int>(values.renderSize.x),
                                        static_cast<unsigned int>(values.renderSize.y)};
    params.InReset = values.reset ? 1 : 0;
    // 준비한 motion은 (이전 − 현재) viewport UV다 → render 픽셀.
    params.InMVScaleX = static_cast<float>(values.renderSize.x);
    params.InMVScaleY = static_cast<float>(values.renderSize.y);
    // 색·깊이·bias mask는 장면 extent 안 view 사각형, motion·출력은 원점이다.
    params.InColorSubrectBase = rect;
    params.InDepthSubrectBase = rect;
    params.InMVSubrectBase = origin;
    params.InTranslucencySubrectBase = rect;
    params.InBiasCurrentColorSubrectBase = rect;
    params.InOutputSubrectBase = origin;
    params.InPreExposure = values.preExposure;
    params.InExposureScale = 1.0f;
    params.InFrameTimeDeltaInMsec = values.deltaMilliseconds;
}

} // namespace

// 평가 pass 람다가 가리키는 프레임 값이다(그래프 arena).
struct NvidiaDlssUpscaler::Evaluation {
    NvidiaDlssUpscaler* self = nullptr;
    Context* context = nullptr;
    render::GraphTexture color;
    render::GraphTexture depth;
    render::GraphTexture motion;
    render::GraphTexture exposure;
    render::GraphTexture bias;
    render::GraphTexture output;
    IntVec2 colorRectMin;
    IntVec2 renderSize;
    Vec2 jitter;
    float preExposure = 1.0f;
    float deltaMilliseconds = 0.0f;
    bool reset = false;
};

Result<UniquePtr<render::TemporalUpscalerAdapter>>
NvidiaDlssUpscaler::Create(Allocator& allocator, graphics::Device& device,
                           const NvidiaDlssIdentity* identity) noexcept {
    using ResultType = Result<UniquePtr<render::TemporalUpscalerAdapter>>;
    auto made = UniquePtr<NvidiaDlssUpscaler>::TryMake(allocator, allocator, device);
    if (!made) {
        return ResultType::Failure(made.Error());
    }

    made.Value()->Initialize(identity);
    return ResultType::Success(Move(made.Value()));
}

NvidiaDlssUpscaler::NvidiaDlssUpscaler(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(&allocator), device_(&device), contexts_(allocator), pending_(allocator),
      inputPasses_(allocator) {
    caps_.supported = false;
    caps_.kind = render::UpscalerKind::Temporal;
    caps_.needsDepth = true;
    caps_.needsMotion = true;
    caps_.needsJitter = true;
    caps_.needsExposure = true;
    caps_.hdrInput = true;
    // DLSS 3 이후 SDK 선명화는 없다(InSharpness 무시).
    caps_.internalSharpen = false;
    caps_.propagatesAlpha = false;
    caps_.orthographic = false;
    // 반투명 bias mask가 반투명 앞 장면 색을 읽는다(50.7절 UP3d bias mask).
    caps_.needsPreTranslucencyColor = true;
    caps_.minFraction = DlssMinFraction;
    caps_.maxFraction = DlssMaxFraction;
}

NvidiaDlssUpscaler::~NvidiaDlssUpscaler() {
    // 렌더러는 Close에서 ReleaseAll을 부른다. 부르지 않고 지우면 여기서 닫는다(ReleaseAll이 먼저
    // 장치 idle을 기다린다).
    if (initialized_) {
        ReleaseAll();
    }
}

void NvidiaDlssUpscaler::Initialize(const NvidiaDlssIdentity* identity) noexcept {
    // project id가 없으면 모듈 Startup이 Warning을 냈다.
    if (identity == nullptr || !identity->IsValid()) {
        Log::Info(LogNvidiaDlss, "NVIDIA DLSS is unsupported: no render.dlss.project_id");
        return;
    }

    auto native = device_->GetNativeDevice();
    if (!native) {
        Log::Info(LogNvidiaDlss,
                  "NVIDIA DLSS is unsupported: the graphics device has no native interop ({Error})",
                  ErrorCodeName(native.Error()));
        return;
    }

    native_ = native.Value();
    identity_ = *identity;
    featurePath_ = identity_.dataPath;
    caps_.version = ReadNvidiaDlssVersion(*allocator_, identity_);
    featureInfo_.PathListInfo.Path = &featurePath_;
    featureInfo_.PathListInfo.Length = 1;
    NVSDK_NGX_Result result = NVSDK_NGX_Result_Fail;
    switch (native_.api) {
    case graphics::NativeApi::D3D11:
        result = NVSDK_NGX_D3D11_Init_with_ProjectID(
            identity_.projectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, identity_.engineVersion,
            identity_.dataPath, static_cast<ID3D11Device*>(native_.device), &featureInfo_);
        break;
    case graphics::NativeApi::D3D12:
        result = NVSDK_NGX_D3D12_Init_with_ProjectID(
            identity_.projectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, identity_.engineVersion,
            identity_.dataPath, static_cast<ID3D12Device*>(native_.device), &featureInfo_);
        break;
    case graphics::NativeApi::Vulkan:
        result = NVSDK_NGX_VULKAN_Init_with_ProjectID(
            identity_.projectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, identity_.engineVersion,
            identity_.dataPath, static_cast<VkInstance>(native_.instance),
            static_cast<VkPhysicalDevice>(native_.physicalDevice),
            static_cast<VkDevice>(native_.device),
            reinterpret_cast<PFN_vkGetInstanceProcAddr>(native_.getInstanceProcAddr),
            reinterpret_cast<PFN_vkGetDeviceProcAddr>(native_.getDeviceProcAddr), &featureInfo_);
        break;
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        Log::Info(LogNvidiaDlss, "NVIDIA DLSS is unsupported: no native graphics API");
        return;
    }

    if (NgxFailed(result)) {
        Log::Info(LogNvidiaDlss,
                  "NVIDIA DLSS is unsupported: NGX initialization failed on {Api} "
                  "(NGX result {Result})",
                  NativeApiName(native_.api), NgxResultCode(result));
        return;
    }

    initialized_ = true;
    switch (native_.api) {
    case graphics::NativeApi::D3D11:
        result = NVSDK_NGX_D3D11_GetCapabilityParameters(&parameters_);
        break;
    case graphics::NativeApi::D3D12:
        result = NVSDK_NGX_D3D12_GetCapabilityParameters(&parameters_);
        break;
    case graphics::NativeApi::Vulkan:
        result = NVSDK_NGX_VULKAN_GetCapabilityParameters(&parameters_);
        break;
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        break;
    }

    if (NgxFailed(result) || parameters_ == nullptr) {
        Log::Info(LogNvidiaDlss,
                  "NVIDIA DLSS is unsupported: NGX capability parameters failed (NGX result "
                  "{Result})",
                  NgxResultCode(result));
        parameters_ = nullptr;
        Shutdown();
        return;
    }

    int available = 0;
    (void)NVSDK_NGX_Parameter_GetI(parameters_, NVSDK_NGX_Parameter_SuperSampling_Available,
                                   &available);
    if (available == 0) {
        int needsDriver = 0;
        unsigned int driverMajor = 0;
        unsigned int driverMinor = 0;
        int initResult = 0;
        (void)NVSDK_NGX_Parameter_GetI(
            parameters_, NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsDriver);
        (void)NVSDK_NGX_Parameter_GetUI(
            parameters_, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMajor, &driverMajor);
        (void)NVSDK_NGX_Parameter_GetUI(
            parameters_, NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMinor, &driverMinor);
        (void)NVSDK_NGX_Parameter_GetI(
            parameters_, NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &initResult);
        if (needsDriver != 0) {
            Log::Info(LogNvidiaDlss,
                      "NVIDIA DLSS is unsupported on {Api}: the driver must be at least "
                      "{Major}.{Minor}",
                      NativeApiName(native_.api), driverMajor, driverMinor);
        } else {
            Log::Info(LogNvidiaDlss,
                      "NVIDIA DLSS is unsupported on {Api}: Super Resolution is not available on "
                      "this adapter (NGX feature result {Result})",
                      NativeApiName(native_.api), static_cast<uint32>(initResult));
        }

        Shutdown();
        return;
    }

    caps_.supported = true;
    Log::Info(LogNvidiaDlss, "NVIDIA DLSS Super Resolution is available on {Api}",
              NativeApiName(native_.api));
}

void NvidiaDlssUpscaler::Shutdown() noexcept {
    if (parameters_ != nullptr) {
        switch (native_.api) {
        case graphics::NativeApi::D3D11:
            (void)NVSDK_NGX_D3D11_DestroyParameters(parameters_);
            break;
        case graphics::NativeApi::D3D12:
            (void)NVSDK_NGX_D3D12_DestroyParameters(parameters_);
            break;
        case graphics::NativeApi::Vulkan:
            (void)NVSDK_NGX_VULKAN_DestroyParameters(parameters_);
            break;
        case graphics::NativeApi::Metal:
        case graphics::NativeApi::None:
            break;
        }

        parameters_ = nullptr;
    }

    if (initialized_) {
        switch (native_.api) {
        case graphics::NativeApi::D3D11:
            (void)NVSDK_NGX_D3D11_Shutdown1(static_cast<ID3D11Device*>(native_.device));
            break;
        case graphics::NativeApi::D3D12:
            (void)NVSDK_NGX_D3D12_Shutdown1(static_cast<ID3D12Device*>(native_.device));
            break;
        case graphics::NativeApi::Vulkan:
            (void)NVSDK_NGX_VULKAN_Shutdown1(static_cast<VkDevice>(native_.device));
            break;
        case graphics::NativeApi::Metal:
        case graphics::NativeApi::None:
            break;
        }

        initialized_ = false;
    }

    caps_.supported = false;
}

render::TemporalUpscalerMethod NvidiaDlssUpscaler::Method() const noexcept {
    return render::TemporalUpscalerMethod::Dlss;
}

render::UpscalerCaps
NvidiaDlssUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    (void)caps;
    return caps_;
}

Result<render::UpscalePlan>
NvidiaDlssUpscaler::Configure(const render::UpscaleConfig& config) const noexcept {
    render::ScaledViewRect rect;
    if (!(config.fraction >= DlssMinFraction && config.fraction <= DlssMaxFraction) ||
        !render::ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        Log::Error(LogNvidiaDlss,
                   "Renderer DLSS needs an output size and a fraction in [1/3, 1] (fraction "
                   "{Fraction})",
                   config.fraction);
        return Result<render::UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    // 내장 TAAU·FSR과 같은 반올림이다(ScaleViewRect).
    render::UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<render::UpscalePlan>::Success(plan);
}

usize NvidiaDlssUpscaler::FindContext(render::RenderSceneId scene,
                                      render::ViewId view) const noexcept {
    for (usize index = 0; index < contexts_.Size(); ++index) {
        if (contexts_[index]->scene == scene && contexts_[index]->view == view) {
            return index;
        }
    }

    return contexts_.Size();
}

void NvidiaDlssUpscaler::RetireFeature(Context& context) noexcept {
    if (context.handle == nullptr) {
        return;
    }

    // 옛 feature만 놓을 목록으로 옮긴다(이 context는 다음 평가에서 새로 만든다 — 기록 대기 pass는
    // context를 가리키므로 옛 feature는 대기 pass가 없다).
    auto retired = UniquePtr<Context>::TryMake(*allocator_);
    if (!retired || !pending_.TryPushBack(Move(retired.Value()))) {
        // GPU가 쓰는 중일 수 있어 지금 놓지 않는다(할당 실패 — feature는 새어 나간다).
        Log::Error(LogNvidiaDlss,
                   "Renderer DLSS could not queue an old feature for release; it is leaked");
        context.handle = nullptr;
        context.used = false;
        context.reset = true;
        return;
    }

    Context& old = *pending_[pending_.Size() - 1];
    old.handle = context.handle;
    old.lastUse = context.lastUse;
    old.used = context.used;
    context.handle = nullptr;
    context.used = false;
    context.lastUse = graphics::GpuFencePoint{};
    context.reset = true;
}

void NvidiaDlssUpscaler::RetireContext(usize index) noexcept {
    // 기록 대기 pass가 이 context를 가리킬 수 있으므로 객체째 놓을 목록으로 옮긴다(주소가 같다).
    if (!pending_.TryReserve(pending_.Size() + 1)) {
        Log::Error(LogNvidiaDlss,
                   "Renderer DLSS could not queue a view's feature for release; it stays until "
                   "the renderer closes");
        return;
    }

    (void)pending_.TryPushBack(Move(contexts_[index]));
    (void)contexts_.TryRemoveAtSwap(index);
}

void NvidiaDlssUpscaler::ReleaseFeature(NVSDK_NGX_Handle* handle) noexcept {
    NVSDK_NGX_Result result = NVSDK_NGX_Result_Success;
    switch (native_.api) {
    case graphics::NativeApi::D3D11:
        result = NVSDK_NGX_D3D11_ReleaseFeature(handle);
        break;
    case graphics::NativeApi::D3D12:
        result = NVSDK_NGX_D3D12_ReleaseFeature(handle);
        break;
    case graphics::NativeApi::Vulkan:
        result = NVSDK_NGX_VULKAN_ReleaseFeature(handle);
        break;
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        break;
    }

    if (NgxFailed(result)) {
        Log::Warning(LogNvidiaDlss,
                     "Renderer DLSS could not release a feature (NGX result "
                     "{Result})",
                     NgxResultCode(result));
    }
}

void NvidiaDlssUpscaler::ReleaseFinished() noexcept {
    if (pending_.IsEmpty()) {
        return;
    }

    // 평가한 프레임의 제출은 lastUse(평가 pass 실행 때의 마지막 제출)보다 크다. 이 검사는 그
    // 프레임을 제출한 뒤(다음 프레임 기록 — AddPasses·TakeRetiredHandles는 그래프 실행 전)에만
    // 돌고 큐는 순서대로 끝나므로, lastUse보다 큰 지금 마지막 제출이 끝났으면 그 프레임도 끝났다
    // (50.7절 6항 구현 메모 — 개정 513).
    const graphics::GpuFencePoint current =
        device_->LastSubmittedFence(graphics::QueueKind::Graphics);
    auto complete = device_->IsFenceComplete(current);
    const bool currentDone = complete && complete.Value();
    for (usize index = pending_.Size(); index > 0; --index) {
        Context& context = *pending_[index - 1];
        if (context.queued && context.queuedGeneration == generation_) {
            continue;
        }

        if (context.handle != nullptr && context.used &&
            !(current.value > context.lastUse.value && currentDone)) {
            continue;
        }

        if (context.handle != nullptr) {
            ReleaseFeature(context.handle);
        }

        (void)pending_.TryRemoveAtSwap(index - 1);
    }
}

void NvidiaDlssUpscaler::WarnOptimalSize(Context& context, IntVec2 renderSize) noexcept {
    const uint32 bit = 1u << static_cast<uint32>(context.quality);
    if ((context.warnedQualities & bit) != 0) {
        return;
    }

    unsigned int optimalWidth = 0;
    unsigned int optimalHeight = 0;
    unsigned int maxWidth = 0;
    unsigned int maxHeight = 0;
    unsigned int minWidth = 0;
    unsigned int minHeight = 0;
    float sharpness = 0.0f;
    const NVSDK_NGX_Result result = NGX_DLSS_GET_OPTIMAL_SETTINGS(
        parameters_, static_cast<unsigned int>(context.outputSize.x),
        static_cast<unsigned int>(context.outputSize.y), context.quality, &optimalWidth,
        &optimalHeight, &maxWidth, &maxHeight, &minWidth, &minHeight, &sharpness);
    if (NgxFailed(result)) {
        return;
    }

    if (math::Abs(static_cast<int32>(optimalWidth) - renderSize.x) > DlssOptimalSizeTolerance ||
        math::Abs(static_cast<int32>(optimalHeight) - renderSize.y) > DlssOptimalSizeTolerance) {
        context.warnedQualities |= bit;
        Log::Warning(LogNvidiaDlss,
                     "Renderer DLSS render size {Width}x{Height} differs from the NGX optimal "
                     "{OptimalWidth}x{OptimalHeight} for output {OutputWidth}x{OutputHeight} "
                     "(quality {Quality})",
                     renderSize.x, renderSize.y, optimalWidth, optimalHeight, context.outputSize.x,
                     context.outputSize.y, static_cast<uint32>(context.quality));
    }
}

Result<render::GraphTexture>
NvidiaDlssUpscaler::AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                              const render::UpscaleInputs& inputs) noexcept {
    using ResultType = Result<render::GraphTexture>;
    if (!caps_.supported) {
        if (!unsupportedLogged_) {
            unsupportedLogged_ = true;
            Log::Error(LogNvidiaDlss, "Renderer DLSS was asked to upscale but is unsupported");
        }

        return ResultType::Failure(ErrorCode::Unsupported);
    }

    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0) {
        Log::Error(LogNvidiaDlss, "Renderer DLSS needs scene color, depth, the engine shaders and "
                                  "a render and output size");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if ((inputs.renderSize.x + 1) * DlssMinFractionDivisor < inputs.outputSize.x ||
        (inputs.renderSize.y + 1) * DlssMinFractionDivisor < inputs.outputSize.y ||
        inputs.renderSize.x > inputs.outputSize.x || inputs.renderSize.y > inputs.outputSize.y) {
        Log::Error(LogNvidiaDlss,
                   "Renderer DLSS render size {RenderX}x{RenderY} is outside [1/3, 1] of the "
                   "output size {OutputX}x{OutputY}",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorExtent.x < inputs.colorRectMin.x + inputs.renderSize.x ||
        inputs.colorExtent.y < inputs.colorRectMin.y + inputs.renderSize.y) {
        Log::Error(LogNvidiaDlss,
                   "Renderer DLSS view rectangle ({X}, {Y}) {Width}x{Height} is outside the scene "
                   "texture {ExtentX}x{ExtentY}",
                   inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                   inputs.renderSize.y, inputs.colorExtent.x, inputs.colorExtent.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseFinished();

    // context 찾기(50.7절 UP3d — render가 최대보다 크거나 출력·품질·flag가 바뀌면 다시 만든다).
    const float fraction =
        static_cast<float>(inputs.renderSize.x) / static_cast<float>(inputs.outputSize.x);
    auto mode = render::NearestUpscalerQualityMode(render::TemporalUpscalerMethod::Dlss, fraction);
    const NVSDK_NGX_PerfQuality_Value quality =
        DlssQualityOf(mode ? mode.Value() : render::UpscalerQualityMode::Quality);
    usize index = FindContext(inputs.scene, inputs.view);
    if (index == contexts_.Size()) {
        auto made = UniquePtr<Context>::TryMake(*allocator_);
        if (!made || !contexts_.TryPushBack(Move(made.Value()))) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        Context& added = *contexts_[index];
        added.scene = inputs.scene;
        added.view = inputs.view;
    }

    Context& context = *contexts_[index];
    const bool keyChanged = inputs.renderSize.x > context.maxRenderSize.x ||
                            inputs.renderSize.y > context.maxRenderSize.y ||
                            inputs.outputSize != context.outputSize || quality != context.quality ||
                            DlssFeatureFlags != context.flags || inputs.dlssModel != context.model;
    if (keyChanged) {
        if (context.handle != nullptr) {
            RetireFeature(context);
        }

        // 새 key는 만들기를 다시 시도하고 실패하면 다시 알린다(50.7절 실패 규칙).
        context.createFailed = false;
        context.failureLogged = false;
    }

    if (context.handle == nullptr && !context.createFailed) {
        context.maxRenderSize = inputs.renderSize;
        context.outputSize = inputs.outputSize;
        context.quality = quality;
        context.flags = DlssFeatureFlags;
        context.model = inputs.dlssModel;
        context.reset = true;
        WarnOptimalSize(context, inputs.renderSize);
    }

    // 공용 입력 pass(motion 준비·반투명 bias mask)다.
    render::ShaderSet& set = *inputs.engineShaders;
    render::UpscalerInputPasses::MotionInputs motionInputs;
    motionInputs.depth = inputs.depth;
    motionInputs.velocity = inputs.motion;
    motionInputs.rectMin = inputs.colorRectMin;
    motionInputs.renderSize = inputs.renderSize;
    motionInputs.textureSize = inputs.renderSize;
    motionInputs.clipToPrevClip = inputs.clipToPrevClip;
    auto motion = inputPasses_.AddMotion(graph, cache, set, motionInputs);
    if (!motion) {
        return ResultType::Failure(motion.Error());
    }

    render::GraphTexture bias = inputs.reactiveMask;
    if (bias.IsNull() && !inputs.preTranslucencyColor.IsNull()) {
        render::UpscalerInputPasses::ReactiveInputs reactiveInputs;
        reactiveInputs.preTranslucencyColor = inputs.preTranslucencyColor;
        reactiveInputs.color = inputs.color;
        reactiveInputs.rectMin = inputs.colorRectMin;
        reactiveInputs.renderSize = inputs.renderSize;
        reactiveInputs.extent = inputs.colorExtent;
        auto made = inputPasses_.AddReactiveMask(graph, cache, set, reactiveInputs);
        if (!made) {
            return ResultType::Failure(made.Error());
        }

        bias = made.Value();
    }

    auto output = render::CreateUpscalerTexture(graph, static_cast<uint32>(inputs.outputSize.x),
                                                static_cast<uint32>(inputs.outputSize.y),
                                                DlssOutputFormat, "DlssOutput");
    auto evaluation = graph.Arena().TryNew<Evaluation>();
    if (!output || !evaluation) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    Evaluation& record = *evaluation.Value();
    record.self = this;
    record.context = &context;
    record.color = inputs.color;
    record.depth = inputs.depth;
    record.motion = motion.Value();
    record.exposure = inputs.exposure;
    record.bias = bias;
    record.output = output.Value();
    record.colorRectMin = inputs.colorRectMin;
    record.renderSize = inputs.renderSize;
    record.jitter = inputs.jitter;
    record.preExposure = inputs.preExposure;
    record.deltaMilliseconds = inputs.deltaTime * MillisecondsPerSecond;
    record.reset = inputs.resetHistory;

    // 외부 기록 compute pass(UP3a1 — NeverParallel이라 장치 기록에 직접 기록된다)다.
    render::GraphPassAccesses accesses(graph);
    accesses.Texture(record.color, graphics::ResourceAccess::SrvCompute);
    accesses.Texture(record.depth, graphics::ResourceAccess::SrvCompute);
    accesses.Texture(record.motion, graphics::ResourceAccess::SrvCompute);
    if (!record.exposure.IsNull()) {
        accesses.Texture(record.exposure, graphics::ResourceAccess::SrvCompute);
    }

    if (!record.bias.IsNull()) {
        accesses.Texture(record.bias, graphics::ResourceAccess::SrvCompute);
    }

    accesses.Texture(record.output, graphics::ResourceAccess::UavCompute);
    const Evaluation* pointer = &record;
    auto added = graph.AddPass(DlssEvaluatePassName, render::GraphPassKind::Compute,
                               render::GraphPassFlags::NeverParallel, accesses,
                               [pointer](render::GraphPassContext& pass) noexcept {
                                   pointer->self->Evaluate(pass, *pointer);
                               });
    if (!added) {
        return ResultType::Failure(added.Error());
    }

    context.queued = true;
    context.queuedGeneration = generation_;
    return ResultType::Success(record.output);
}

void NvidiaDlssUpscaler::Evaluate(render::GraphPassContext& pass,
                                  const Evaluation& evaluation) noexcept {
    Context& context = *evaluation.context;
    context.queued = false;
    if (context.handle == nullptr && context.createFailed) {
        // 이 key로 만들기가 실패했다(Error는 냈다 — 출력은 정의되지 않는다).
        return;
    }

    graphics::CommandContext& commands = pass.Commands();
    const auto nativeOf = [&](render::GraphTexture texture) noexcept {
        return texture.IsNull()
                   ? Result<graphics::NativeTexture>::Success(graphics::NativeTexture{})
                   : commands.GetNativeTexture(pass.Texture(texture));
    };
    const auto fail = [&context](const char* what, uint32 code) noexcept {
        // 틀린 값을 조용히 쓰지 않는다(context마다 Error 한 번 — 이 프레임 출력은 정의되지 않는다).
        if (!context.failureLogged) {
            context.failureLogged = true;
            Log::Error(LogNvidiaDlss,
                       "Renderer DLSS could not {What} (code {Code}); the upscaled image of this "
                       "view is undefined",
                       what, code);
        }
    };

    auto color = nativeOf(evaluation.color);
    auto depth = nativeOf(evaluation.depth);
    auto motion = nativeOf(evaluation.motion);
    auto exposure = nativeOf(evaluation.exposure);
    auto bias = nativeOf(evaluation.bias);
    auto output = nativeOf(evaluation.output);
    if (!color || !depth || !motion || !exposure || !bias || !output) {
        fail("read its native textures", 0);
        return;
    }

    auto native = commands.BeginNativeCommands();
    if (!native) {
        fail("open the native command list", static_cast<uint32>(native.Error()));
        return;
    }

    void* list = native.Value().commands;
    NVSDK_NGX_Result result = NVSDK_NGX_Result_Success;
    const char* stage = "evaluate the feature";
    if (context.handle == nullptr) {
        stage = "create the feature";
        NVSDK_NGX_DLSS_Create_Params create{};
        create.Feature.InWidth = static_cast<unsigned int>(context.maxRenderSize.x);
        create.Feature.InHeight = static_cast<unsigned int>(context.maxRenderSize.y);
        create.Feature.InTargetWidth = static_cast<unsigned int>(context.outputSize.x);
        create.Feature.InTargetHeight = static_cast<unsigned int>(context.outputSize.y);
        create.Feature.InPerfQualityValue = context.quality;
        create.InFeatureCreateFlags = context.flags;
        create.InEnableOutputSubrects = false;
        SetDlssModel(*parameters_, context.model);
        switch (native_.api) {
        case graphics::NativeApi::D3D11:
            result = NGX_D3D11_CREATE_DLSS_EXT(static_cast<ID3D11DeviceContext*>(list),
                                               &context.handle, parameters_, &create);
            break;
        case graphics::NativeApi::D3D12:
            result = NGX_D3D12_CREATE_DLSS_EXT(static_cast<ID3D12GraphicsCommandList*>(list),
                                               DlssNodeMask, DlssNodeMask, &context.handle,
                                               parameters_, &create);
            break;
        case graphics::NativeApi::Vulkan:
            result = NGX_VULKAN_CREATE_DLSS_EXT1(
                static_cast<VkDevice>(native_.device), static_cast<VkCommandBuffer>(list),
                DlssNodeMask, DlssNodeMask, &context.handle, parameters_, &create);
            break;
        case graphics::NativeApi::Metal:
        case graphics::NativeApi::None:
            result = NVSDK_NGX_Result_Fail;
            break;
        }

        if (NgxFailed(result)) {
            context.handle = nullptr;
            context.createFailed = true;
        } else {
            stage = "evaluate the feature";
            Log::Info(LogNvidiaDlss,
                      "Renderer DLSS made a feature: render {RenderX}x{RenderY}, output "
                      "{OutputX}x{OutputY}, quality {Quality}, model {Model}",
                      context.maxRenderSize.x, context.maxRenderSize.y, context.outputSize.x,
                      context.outputSize.y, static_cast<uint32>(context.quality),
                      DlssModelName(context.model));
        }
    }

    if (context.handle != nullptr) {
        context.used = true;
        const bool reset = evaluation.reset || context.reset;
        struct {
            IntVec2 colorRectMin;
            IntVec2 renderSize;
            Vec2 jitter;
            bool reset;
            float preExposure;
            float deltaMilliseconds;
        } values{evaluation.colorRectMin, evaluation.renderSize,       evaluation.jitter, reset,
                 evaluation.preExposure,  evaluation.deltaMilliseconds};
        switch (native_.api) {
        case graphics::NativeApi::D3D11: {
            NVSDK_NGX_D3D11_DLSS_Eval_Params params{};
            params.Feature.pInColor = static_cast<ID3D11Resource*>(color.Value().resource);
            params.Feature.pInOutput = static_cast<ID3D11Resource*>(output.Value().resource);
            params.pInDepth = static_cast<ID3D11Resource*>(depth.Value().resource);
            params.pInMotionVectors = static_cast<ID3D11Resource*>(motion.Value().resource);
            params.pInExposureTexture = static_cast<ID3D11Resource*>(exposure.Value().resource);
            params.pInBiasCurrentColorMask = static_cast<ID3D11Resource*>(bias.Value().resource);
            FillEvaluation(params, values);
            result = NGX_D3D11_EVALUATE_DLSS_EXT(static_cast<ID3D11DeviceContext*>(list),
                                                 context.handle, parameters_, &params);
            break;
        }
        case graphics::NativeApi::D3D12: {
            NVSDK_NGX_D3D12_DLSS_Eval_Params params{};
            params.Feature.pInColor = static_cast<ID3D12Resource*>(color.Value().resource);
            params.Feature.pInOutput = static_cast<ID3D12Resource*>(output.Value().resource);
            params.pInDepth = static_cast<ID3D12Resource*>(depth.Value().resource);
            params.pInMotionVectors = static_cast<ID3D12Resource*>(motion.Value().resource);
            params.pInExposureTexture = static_cast<ID3D12Resource*>(exposure.Value().resource);
            params.pInBiasCurrentColorMask = static_cast<ID3D12Resource*>(bias.Value().resource);
            FillEvaluation(params, values);
            result = NGX_D3D12_EVALUATE_DLSS_EXT(static_cast<ID3D12GraphicsCommandList*>(list),
                                                 context.handle, parameters_, &params);
            break;
        }
        case graphics::NativeApi::Vulkan: {
            NVSDK_NGX_Resource_VK colorResource = VulkanResource(color.Value(), false, false);
            NVSDK_NGX_Resource_VK outputResource = VulkanResource(output.Value(), false, true);
            NVSDK_NGX_Resource_VK depthResource = VulkanResource(depth.Value(), true, false);
            NVSDK_NGX_Resource_VK motionResource = VulkanResource(motion.Value(), false, false);
            NVSDK_NGX_Resource_VK exposureResource = VulkanResource(exposure.Value(), false, false);
            NVSDK_NGX_Resource_VK biasResource = VulkanResource(bias.Value(), false, false);
            NVSDK_NGX_VK_DLSS_Eval_Params params{};
            params.Feature.pInColor = &colorResource;
            params.Feature.pInOutput = &outputResource;
            params.pInDepth = &depthResource;
            params.pInMotionVectors = &motionResource;
            params.pInExposureTexture = evaluation.exposure.IsNull() ? nullptr : &exposureResource;
            params.pInBiasCurrentColorMask = evaluation.bias.IsNull() ? nullptr : &biasResource;
            FillEvaluation(params, values);
            result = NGX_VULKAN_EVALUATE_DLSS_EXT(static_cast<VkCommandBuffer>(list),
                                                  context.handle, parameters_, &params);
            break;
        }
        case graphics::NativeApi::Metal:
        case graphics::NativeApi::None:
            result = NVSDK_NGX_Result_Fail;
            break;
        }
    }

    commands.EndNativeCommands();
    if (context.handle != nullptr) {
        // 평가한 프레임의 제출은 이보다 크다(그 프레임 EndFrame이 이 pass 뒤에 제출한다 — 해제
        // 검사는 그 제출 뒤 프레임에서 한다, ReleaseFinished).
        context.lastUse = pass.Device().LastSubmittedFence(graphics::QueueKind::Graphics);
    }

    if (NgxFailed(result)) {
        fail(stage, NgxResultCode(result));
        return;
    }

    context.reset = false;
}

void NvidiaDlssUpscaler::RetireView(render::ViewId view) noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        if (contexts_[index - 1]->view == view) {
            RetireContext(index - 1);
        }
    }
}

void NvidiaDlssUpscaler::RetireSceneView(render::RenderSceneId scene,
                                         render::ViewId view) noexcept {
    const usize index = FindContext(scene, view);
    if (index != contexts_.Size()) {
        RetireContext(index);
    }
}

void NvidiaDlssUpscaler::ReleaseAll() noexcept {
    // 렌더러 Close는 lane 장치 idle 앞이다(RenderLane::CloseResources) — 마지막 프레임이 아직
    // feature를 쓸 수 있어 먼저 기다린다(50.7절 6항).
    if (!contexts_.IsEmpty() || !pending_.IsEmpty()) {
        if (auto idle = device_->WaitIdle(); !idle) {
            Log::Warning(LogNvidiaDlss,
                         "Renderer DLSS could not wait for the device before releasing its "
                         "features: {Error}",
                         ErrorCodeName(idle.Error()));
        }
    }

    for (UniquePtr<Context>& context : contexts_) {
        if (context->handle != nullptr) {
            ReleaseFeature(context->handle);
        }
    }

    for (UniquePtr<Context>& context : pending_) {
        if (context->handle != nullptr) {
            ReleaseFeature(context->handle);
        }
    }

    contexts_.Clear();
    pending_.Clear();
    inputPasses_.Reset();
    Shutdown();
}

void NvidiaDlssUpscaler::TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept {
    (void)retired;
    // 렌더러는 그래프를 기록하기 전에 부른다 — 지난 그래프는 끝났다(세대를 넘긴다).
    ++generation_;
    ReleaseFinished();
}

} // namespace rocks::dlss
