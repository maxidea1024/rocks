#include "IntelXeSSUpscaler.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/TemporalUpscalerSelection.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/ViewResolution.h>

#include "IntelXeSSLog.h"
#include "IntelXeSSVulkanExtensions.h"

// XeSS Super Resolution 어댑터다(Docs/Design/Renderer 50.8절 UP4d).
namespace rocks::xess {

namespace {

TraceScopeName XeSSEvaluatePassName("Renderer.XeSSEvaluate");

// XeSS 품질 범위다(UltraPerformance 1/3 — NativeAA 1). render 크기는 비율을 반올림한 값이라 축마다
// 1픽셀 모자랄 수 있다(XeSSMinFractionDivisor — 출력 ÷ render의 최대).
constexpr float XeSSMinFraction = 1.0f / 3.0f;
constexpr float XeSSMaxFraction = 1.0f;
constexpr int32 XeSSMinFractionDivisor = 3;
// 출력은 렌더러 장면 색 형식이다(RendererSceneColorFormat — FSR·DLSS와 같다).
constexpr graphics::PixelFormat XeSSOutputFormat = graphics::PixelFormat::RGBA16Float;
// 단일 GPU node mask다.
constexpr uint32_t XeSSNodeMask = 1;
// 최적 render 크기와 이만큼 넘게 다르면 Warning이다(픽셀).
constexpr int32 XeSSOptimalSizeTolerance = 1;

// 렌더러 품질 모드의 XeSS 품질 값이다(50.8절 UP4d).
xess_quality_settings_t XeSSQualityOf(render::UpscalerQualityMode mode) noexcept {
    switch (mode) {
    case render::UpscalerQualityMode::NativeAA:
        return XESS_QUALITY_SETTING_AA;
    case render::UpscalerQualityMode::Balanced:
        return XESS_QUALITY_SETTING_BALANCED;
    case render::UpscalerQualityMode::Performance:
        return XESS_QUALITY_SETTING_PERFORMANCE;
    case render::UpscalerQualityMode::UltraPerformance:
        return XESS_QUALITY_SETTING_ULTRA_PERFORMANCE;
    case render::UpscalerQualityMode::Custom:
    case render::UpscalerQualityMode::Quality:
        break;
    }

    return XESS_QUALITY_SETTING_QUALITY;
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

// XeSS 로그(Warning 이상)를 Rocks 로그로 옮긴다. XeSS가 다른 스레드에서 부를 수 있다(로그는 스레드
// 안전하다). 문구는 호출 동안만 유효하다.
void ForwardXeSSLog(const char* message, xess_logging_level_t level) {
    if (message == nullptr) {
        return;
    }

    if (level >= XESS_LOGGING_LEVEL_ERROR) {
        Log::Error(LogIntelXeSS, "XeSS: {Message}", message);
    } else {
        Log::Warning(LogIntelXeSS, "XeSS: {Message}", message);
    }
}

// native 텍스처의 XeSS Vulkan 그림 정보다(depth는 depth aspect, 없는 텍스처는 빈 값).
xess_vk_image_view_info VulkanImage(const graphics::NativeTexture& texture, bool depth) noexcept {
    xess_vk_image_view_info info{};
    if (texture.resource == nullptr) {
        return info;
    }

    info.imageView = static_cast<VkImageView>(texture.view);
    info.image = static_cast<VkImage>(texture.resource);
    info.subresourceRange.aspectMask =
        depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    info.subresourceRange.baseMipLevel = texture.firstMip;
    info.subresourceRange.levelCount = texture.mipCount;
    info.subresourceRange.baseArrayLayer = texture.firstSlice;
    info.subresourceRange.layerCount = texture.sliceCount;
    info.format = static_cast<VkFormat>(texture.format);
    info.width = texture.width;
    info.height = texture.height;
    return info;
}

// API마다 같은 실행 값이다(jitter·입력 크기·사각형 원점·이력 — 50.8절 UP4d 평가).
template <typename Params, typename Values>
void FillExecution(Params& params, const Values& values) noexcept {
    const xess_coord_t rect{static_cast<uint32_t>(values.colorRectMin.x),
                            static_cast<uint32_t>(values.colorRectMin.y)};
    const xess_coord_t origin{0u, 0u};
    params.jitterOffsetX = values.jitter.x;
    params.jitterOffsetY = values.jitter.y;
    // 노출 텍스처가 없으면 값 1이다(UpscaleInputs::exposure null은 노출 1). pre-exposure는
    // xessSetExposureMultiplier가 뺀다.
    params.exposureScale = 1.0f;
    params.resetHistory = values.reset ? 1u : 0u;
    params.inputWidth = static_cast<uint32_t>(values.renderSize.x);
    params.inputHeight = static_cast<uint32_t>(values.renderSize.y);
    // 색·깊이·반응 mask는 장면 extent 안 view 사각형, motion·출력은 원점이다.
    params.inputColorBase = rect;
    params.inputMotionVectorBase = origin;
    params.inputDepthBase = rect;
    params.inputResponsiveMaskBase = rect;
    params.outputColorBase = origin;
}

} // namespace

// 평가 pass 람다가 가리키는 프레임 값이다(그래프 arena).
struct IntelXeSSUpscaler::Evaluation {
    IntelXeSSUpscaler* self = nullptr;
    Context* context = nullptr;
    render::GraphTexture color;
    render::GraphTexture depth;
    render::GraphTexture motion;
    render::GraphTexture exposure;
    render::GraphTexture mask;
    render::GraphTexture output;
    IntVec2 colorRectMin;
    IntVec2 renderSize;
    Vec2 jitter;
    float preExposure = 1.0f;
    bool reset = false;
};

Result<UniquePtr<render::TemporalUpscalerAdapter>>
IntelXeSSUpscaler::Create(Allocator& allocator, graphics::Device& device, IntelXeSSLibrary* library,
                          const IntelXeSSVulkanExtensions* vulkan) noexcept {
    using ResultType = Result<UniquePtr<render::TemporalUpscalerAdapter>>;
    auto made = UniquePtr<IntelXeSSUpscaler>::TryMake(allocator, allocator, device);
    if (!made) {
        return ResultType::Failure(made.Error());
    }

    made.Value()->Initialize(library, vulkan);
    return ResultType::Success(Move(made.Value()));
}

IntelXeSSUpscaler::IntelXeSSUpscaler(Allocator& allocator, graphics::Device& device) noexcept
    : allocator_(&allocator), device_(&device), contexts_(allocator), pending_(allocator),
      inputPasses_(allocator) {
    caps_.supported = false;
    caps_.kind = render::UpscalerKind::Temporal;
    caps_.needsDepth = true;
    caps_.needsMotion = true;
    caps_.needsJitter = true;
    caps_.needsExposure = true;
    caps_.hdrInput = true;
    caps_.internalSharpen = false;
    // XeSS는 출력 알파를 1로 채운다.
    caps_.propagatesAlpha = false;
    caps_.orthographic = false;
    // 반응 mask가 반투명 앞 장면 색을 읽는다(50.8절 UP4d — 공용 반응 mask).
    caps_.needsPreTranslucencyColor = true;
    caps_.minFraction = XeSSMinFraction;
    caps_.maxFraction = XeSSMaxFraction;
}

IntelXeSSUpscaler::~IntelXeSSUpscaler() {
    // 렌더러는 Close에서 ReleaseAll을 부른다. 부르지 않고 지우면 여기서 지운다(ReleaseAll이 먼저
    // 장치 idle을 기다린다).
    if (!contexts_.IsEmpty() || !pending_.IsEmpty()) {
        ReleaseAll();
    }
}

xess_result_t IntelXeSSUpscaler::CreateHandle(xess_context_handle_t& handle) noexcept {
    handle = nullptr;
    switch (native_.api) {
    case graphics::NativeApi::D3D12:
        return functions_.d3d12CreateContext(static_cast<ID3D12Device*>(native_.device), &handle);
    case graphics::NativeApi::Vulkan:
        return functions_.vkCreateContext(static_cast<VkInstance>(native_.instance),
                                          static_cast<VkPhysicalDevice>(native_.physicalDevice),
                                          static_cast<VkDevice>(native_.device), &handle);
    case graphics::NativeApi::D3D11:
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        break;
    }

    return XESS_RESULT_ERROR_UNSUPPORTED;
}

void IntelXeSSUpscaler::Initialize(IntelXeSSLibrary* library,
                                   const IntelXeSSVulkanExtensions* vulkan) noexcept {
    if (library == nullptr) {
        Log::Info(LogIntelXeSS, "Intel XeSS is unsupported: the plugin has no XeSS library");
        return;
    }

    // 열 수 없으면 라이브러리가 사유를 Info로 남겼다.
    if (!library->Bind(functions_)) {
        return;
    }

    auto native = device_->GetNativeDevice();
    if (!native) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS is unsupported: the graphics device has no native interop ({Error})",
                  ErrorCodeName(native.Error()));
        return;
    }

    native_ = native.Value();
    if (native_.api != graphics::NativeApi::D3D12 && native_.api != graphics::NativeApi::Vulkan) {
        // D3D11 XeSS는 Intel Arc 전용 따로 된 라이브러리다(50.2절 D7).
        Log::Info(LogIntelXeSS, "Intel XeSS is unsupported on {Api}: only D3D12 and Vulkan",
                  NativeApiName(native_.api));
        return;
    }

    // Vulkan XeSS는 장치 생성 때 XeSS 확장·기능을 켜야 한다(50.8절 개정 517 — 켜지 않은 장치에서도
    // 시험 context는 만들어진다).
    if (native_.api == graphics::NativeApi::Vulkan &&
        (vulkan == nullptr || !vulkan->VulkanDeviceReady())) {
        Log::Info(LogIntelXeSS, "Intel XeSS is unsupported on Vulkan: the Vulkan device was "
                                "created without the XeSS extensions and features");
        return;
    }

    // 시험 context로 장치·드라이버 지원을 판정한다(GPU 일 없음 — 바로 지운다).
    xess_context_handle_t probe = nullptr;
    const xess_result_t result = CreateHandle(probe);
    if (XeSSFailed(result) || probe == nullptr) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS is unsupported on {Api}: context creation failed (XeSS result "
                  "{Result})",
                  NativeApiName(native_.api), XeSSResultCode(result));
        return;
    }

    if (functions_.isOptimalDriver(probe) == XESS_RESULT_WARNING_OLD_DRIVER) {
        Log::Warning(LogIntelXeSS, "Intel XeSS runs on an old graphics driver; performance or "
                                   "image quality may be degraded");
    }

    xess_version_t version{};
    (void)functions_.getVersion(&version);
    caps_.version = render::UpscalerVersion{version.major, version.minor, version.patch};
    DestroyHandle(probe);
    caps_.supported = true;
    Log::Info(LogIntelXeSS,
              "Intel XeSS Super Resolution {Major}.{Minor}.{Patch} is available on {Api}",
              static_cast<uint32>(version.major), static_cast<uint32>(version.minor),
              static_cast<uint32>(version.patch), NativeApiName(native_.api));
}

render::TemporalUpscalerMethod IntelXeSSUpscaler::Method() const noexcept {
    return render::TemporalUpscalerMethod::XeSS;
}

render::UpscalerCaps IntelXeSSUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    (void)caps;
    return caps_;
}

Result<render::UpscalePlan>
IntelXeSSUpscaler::Configure(const render::UpscaleConfig& config) const noexcept {
    render::ScaledViewRect rect;
    if (!(config.fraction >= XeSSMinFraction && config.fraction <= XeSSMaxFraction) ||
        !render::ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS needs an output size and a fraction in [1/3, 1] (fraction "
                   "{Fraction})",
                   config.fraction);
        return Result<render::UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    // 내장 TAAU·FSR·DLSS와 같은 반올림이다(ScaleViewRect).
    render::UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<render::UpscalePlan>::Success(plan);
}

usize IntelXeSSUpscaler::FindContext(render::RenderSceneId scene,
                                     render::ViewId view) const noexcept {
    for (usize index = 0; index < contexts_.Size(); ++index) {
        if (contexts_[index]->scene == scene && contexts_[index]->view == view) {
            return index;
        }
    }

    return contexts_.Size();
}

void IntelXeSSUpscaler::Fail(Context& context, const char* what, int32 code) noexcept {
    // 틀린 값을 조용히 쓰지 않는다(context마다 Error 한 번 — 이 view 출력은 정의되지 않는다).
    if (!context.failureLogged) {
        context.failureLogged = true;
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS could not {What} (code {Code}); the upscaled image of this "
                   "view is undefined",
                   what, code);
    }
}

void IntelXeSSUpscaler::DestroyHandle(xess_context_handle_t handle) noexcept {
    const xess_result_t result = functions_.destroyContext(handle);
    if (XeSSFailed(result)) {
        Log::Warning(LogIntelXeSS,
                     "Renderer XeSS could not destroy a context (XeSS result {Result})",
                     XeSSResultCode(result));
    }
}

void IntelXeSSUpscaler::OpenContext(Context& context, IntVec2 renderSize) noexcept {
    xess_context_handle_t handle = nullptr;
    xess_result_t result = CreateHandle(handle);
    if (XeSSFailed(result) || handle == nullptr) {
        context.openFailed = true;
        Fail(context, "create a context", XeSSResultCode(result));
        return;
    }

    (void)functions_.setLoggingCallback(handle, XESS_LOGGING_LEVEL_WARNING, &ForwardXeSSLog);

    // 품질 고르기(50.8절 UP4d): 가장 가까운 모드에서 시작해 입력 범위가 render 크기를 담을 때까지
    // 낮은 품질 쪽으로 간다.
    const float fraction =
        static_cast<float>(renderSize.x) / static_cast<float>(context.outputSize.x);
    auto nearest =
        render::NearestUpscalerQualityMode(render::TemporalUpscalerMethod::XeSS, fraction);
    const uint32 first =
        static_cast<uint32>(nearest ? nearest.Value() : render::UpscalerQualityMode::Quality);
    const xess_2d_t output{static_cast<uint32_t>(context.outputSize.x),
                           static_cast<uint32_t>(context.outputSize.y)};
    xess_2d_t optimal{};
    xess_2d_t minimum{};
    xess_2d_t maximum{};
    xess_quality_settings_t quality = XESS_QUALITY_SETTING_QUALITY;
    bool covered = false;
    for (uint32 index = first;
         index <= static_cast<uint32>(render::UpscalerQualityMode::UltraPerformance) && !covered;
         ++index) {
        quality = XeSSQualityOf(static_cast<render::UpscalerQualityMode>(index));
        result = functions_.getOptimalInputResolution(handle, &output, quality, &optimal, &minimum,
                                                      &maximum);
        if (XeSSFailed(result)) {
            break;
        }

        covered = renderSize.x >= static_cast<int32>(minimum.x) &&
                  renderSize.y >= static_cast<int32>(minimum.y) &&
                  renderSize.x <= static_cast<int32>(maximum.x) &&
                  renderSize.y <= static_cast<int32>(maximum.y);
    }

    if (!covered) {
        DestroyHandle(handle);
        context.openFailed = true;
        if (XeSSFailed(result)) {
            Fail(context, "query its input resolution range", XeSSResultCode(result));
        } else if (!context.failureLogged) {
            context.failureLogged = true;
            Log::Error(LogIntelXeSS,
                       "Renderer XeSS has no quality whose input range holds the render size "
                       "{Width}x{Height} for output {OutputWidth}x{OutputHeight}; the upscaled "
                       "image of this view is undefined",
                       renderSize.x, renderSize.y, context.outputSize.x, context.outputSize.y);
        }

        return;
    }

    // 초기화는 막는 호출이다(커널 JIT·내부 자원 — lane 스레드, 명령 목록 없음).
    switch (native_.api) {
    case graphics::NativeApi::D3D12: {
        xess_d3d12_init_params_t params{};
        params.outputResolution = output;
        params.qualitySetting = quality;
        params.initFlags = context.flags;
        params.creationNodeMask = XeSSNodeMask;
        params.visibleNodeMask = XeSSNodeMask;
        result = functions_.d3d12Init(handle, &params);
        break;
    }
    case graphics::NativeApi::Vulkan: {
        xess_vk_init_params_t params{};
        params.outputResolution = output;
        params.qualitySetting = quality;
        params.initFlags = context.flags;
        params.creationNodeMask = XeSSNodeMask;
        params.visibleNodeMask = XeSSNodeMask;
        result = functions_.vkInit(handle, &params);
        break;
    }
    case graphics::NativeApi::D3D11:
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        result = XESS_RESULT_ERROR_UNSUPPORTED;
        break;
    }

    if (XeSSFailed(result)) {
        DestroyHandle(handle);
        context.openFailed = true;
        Fail(context, "initialize a context", XeSSResultCode(result));
        return;
    }

    context.handle = handle;
    context.quality = quality;
    context.minInput = IntVec2(static_cast<int32>(minimum.x), static_cast<int32>(minimum.y));
    context.maxInput = IntVec2(static_cast<int32>(maximum.x), static_cast<int32>(maximum.y));
    context.reset = true;
    context.used = false;
    const uint32 bit = 1u << (static_cast<uint32>(quality) -
                              static_cast<uint32>(XESS_QUALITY_SETTING_ULTRA_PERFORMANCE));
    if ((context.warnedQualities & bit) == 0 &&
        (math::Abs(static_cast<int32>(optimal.x) - renderSize.x) > XeSSOptimalSizeTolerance ||
         math::Abs(static_cast<int32>(optimal.y) - renderSize.y) > XeSSOptimalSizeTolerance)) {
        context.warnedQualities |= bit;
        Log::Warning(LogIntelXeSS,
                     "Renderer XeSS render size {Width}x{Height} differs from the XeSS optimal "
                     "{OptimalWidth}x{OptimalHeight} for output {OutputWidth}x{OutputHeight} "
                     "(quality {Quality})",
                     renderSize.x, renderSize.y, optimal.x, optimal.y, context.outputSize.x,
                     context.outputSize.y, static_cast<int32>(quality));
    }
}

void IntelXeSSUpscaler::RetireHandle(Context& context) noexcept {
    if (context.handle == nullptr) {
        return;
    }

    // 옛 context만 놓을 목록으로 옮긴다(이 칸은 새로 연다 — 기록 대기 pass는 칸을 가리키므로 옛
    // context에는 대기 pass가 없다).
    auto retired = UniquePtr<Context>::TryMake(*allocator_);
    if (!retired || !pending_.TryPushBack(Move(retired.Value()))) {
        // GPU가 쓰는 중일 수 있어 지금 지우지 않는다(할당 실패 — context는 새어 나간다).
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS could not queue an old context for release; it is leaked");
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

void IntelXeSSUpscaler::RetireContext(usize index) noexcept {
    // 기록 대기 pass가 이 context를 가리킬 수 있으므로 객체째 놓을 목록으로 옮긴다(주소가 같다).
    if (!pending_.TryReserve(pending_.Size() + 1)) {
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS could not queue a view's context for release; it stays until "
                   "the renderer closes");
        return;
    }

    (void)pending_.TryPushBack(Move(contexts_[index]));
    (void)contexts_.TryRemoveAtSwap(index);
}

void IntelXeSSUpscaler::ReleaseFinished() noexcept {
    if (pending_.IsEmpty()) {
        return;
    }

    // DLSS와 같은 규칙이다(50.7절 6항 구현 메모 — 개정 513): 이 검사는 평가한 프레임을 제출한
    // 뒤에만 돌고 큐는 순서대로 끝나므로, lastUse보다 큰 지금 마지막 제출이 끝났으면 그 프레임도
    // 끝났다.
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
            DestroyHandle(context.handle);
        }

        (void)pending_.TryRemoveAtSwap(index - 1);
    }
}

Result<render::GraphTexture>
IntelXeSSUpscaler::AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                             const render::UpscaleInputs& inputs) noexcept {
    using ResultType = Result<render::GraphTexture>;
    if (!caps_.supported) {
        if (!unsupportedLogged_) {
            unsupportedLogged_ = true;
            Log::Error(LogIntelXeSS, "Renderer XeSS was asked to upscale but is unsupported");
        }

        return ResultType::Failure(ErrorCode::Unsupported);
    }

    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0) {
        Log::Error(LogIntelXeSS, "Renderer XeSS needs scene color, depth, the engine shaders and "
                                 "a render and output size");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if ((inputs.renderSize.x + 1) * XeSSMinFractionDivisor < inputs.outputSize.x ||
        (inputs.renderSize.y + 1) * XeSSMinFractionDivisor < inputs.outputSize.y ||
        inputs.renderSize.x > inputs.outputSize.x || inputs.renderSize.y > inputs.outputSize.y) {
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS render size {RenderX}x{RenderY} is outside [1/3, 1] of the "
                   "output size {OutputX}x{OutputY}",
                   inputs.renderSize.x, inputs.renderSize.y, inputs.outputSize.x,
                   inputs.outputSize.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorExtent.x < inputs.colorRectMin.x + inputs.renderSize.x ||
        inputs.colorExtent.y < inputs.colorRectMin.y + inputs.renderSize.y) {
        Log::Error(LogIntelXeSS,
                   "Renderer XeSS view rectangle ({X}, {Y}) {Width}x{Height} is outside the scene "
                   "texture {ExtentX}x{ExtentY}",
                   inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                   inputs.renderSize.y, inputs.colorExtent.x, inputs.colorExtent.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseFinished();

    // context 찾기(50.8절 UP4d — 출력 크기·flag가 바뀌거나 render가 입력 범위 밖이면 다시 연다).
    const bool hasMask = !inputs.reactiveMask.IsNull() || !inputs.preTranslucencyColor.IsNull();
    const uint32 flags =
        static_cast<uint32>(XESS_INIT_FLAG_INVERTED_DEPTH) |
        (inputs.exposure.IsNull() ? 0u
                                  : static_cast<uint32>(XESS_INIT_FLAG_EXPOSURE_SCALE_TEXTURE)) |
        (hasMask ? static_cast<uint32>(XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK) : 0u);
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
    const bool keyChanged = inputs.outputSize != context.outputSize || flags != context.flags;
    if (context.handle != nullptr &&
        (keyChanged || inputs.renderSize.x < context.minInput.x ||
         inputs.renderSize.y < context.minInput.y || inputs.renderSize.x > context.maxInput.x ||
         inputs.renderSize.y > context.maxInput.y)) {
        RetireHandle(context);
    }

    if (keyChanged) {
        context.outputSize = inputs.outputSize;
        context.flags = flags;
        context.openFailed = false;
        context.failureLogged = false;
    }

    if (context.handle == nullptr && !context.openFailed) {
        OpenContext(context, inputs.renderSize);
    }

    // 공용 입력 pass(motion 준비·반응 mask)다.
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

    render::GraphTexture mask = inputs.reactiveMask;
    if (mask.IsNull() && !inputs.preTranslucencyColor.IsNull()) {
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

        mask = made.Value();
    }

    auto output = render::CreateUpscalerTexture(graph, static_cast<uint32>(inputs.outputSize.x),
                                                static_cast<uint32>(inputs.outputSize.y),
                                                XeSSOutputFormat, "XeSSOutput");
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
    record.mask = mask;
    record.output = output.Value();
    record.colorRectMin = inputs.colorRectMin;
    record.renderSize = inputs.renderSize;
    record.jitter = inputs.jitter;
    record.preExposure = inputs.preExposure;
    record.reset = inputs.resetHistory;

    // 외부 기록 compute pass(UP3a1 — NeverParallel이라 장치 기록에 직접 기록된다)다.
    render::GraphPassAccesses accesses(graph);
    accesses.Texture(record.color, graphics::ResourceAccess::SrvCompute);
    accesses.Texture(record.depth, graphics::ResourceAccess::SrvCompute);
    accesses.Texture(record.motion, graphics::ResourceAccess::SrvCompute);
    if (!record.exposure.IsNull()) {
        accesses.Texture(record.exposure, graphics::ResourceAccess::SrvCompute);
    }

    if (!record.mask.IsNull()) {
        accesses.Texture(record.mask, graphics::ResourceAccess::SrvCompute);
    }

    accesses.Texture(record.output, graphics::ResourceAccess::UavCompute);
    const Evaluation* pointer = &record;
    auto added = graph.AddPass(XeSSEvaluatePassName, render::GraphPassKind::Compute,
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

void IntelXeSSUpscaler::Evaluate(render::GraphPassContext& pass,
                                 const Evaluation& evaluation) noexcept {
    Context& context = *evaluation.context;
    context.queued = false;
    // 열기가 실패했다(Error 한 번은 열기가 냈다 — 출력은 정의되지 않는다).
    if (context.handle == nullptr) {
        return;
    }

    graphics::CommandContext& commands = pass.Commands();
    const auto nativeOf = [&](render::GraphTexture texture) noexcept {
        return texture.IsNull()
                   ? Result<graphics::NativeTexture>::Success(graphics::NativeTexture{})
                   : commands.GetNativeTexture(pass.Texture(texture));
    };

    auto color = nativeOf(evaluation.color);
    auto depth = nativeOf(evaluation.depth);
    auto motion = nativeOf(evaluation.motion);
    auto exposure = nativeOf(evaluation.exposure);
    auto mask = nativeOf(evaluation.mask);
    auto output = nativeOf(evaluation.output);
    if (!color || !depth || !motion || !exposure || !mask || !output) {
        Fail(context, "read its native textures", 0);
        return;
    }

    auto native = commands.BeginNativeCommands();
    if (!native) {
        Fail(context, "open the native command list", static_cast<int32>(native.Error()));
        return;
    }

    // 준비한 motion은 (이전 − 현재) viewport UV다 → render 픽셀(XeSS는 현재 → 이전 픽셀).
    // pre-exposure 색은 노출에 1 / preExposure를 곱한다(XeSS가 출력에 역을 곱한다).
    const float preExposure = evaluation.preExposure > 0.0f ? evaluation.preExposure : 1.0f;
    (void)functions_.setVelocityScale(context.handle, static_cast<float>(evaluation.renderSize.x),
                                      static_cast<float>(evaluation.renderSize.y));
    (void)functions_.setExposureMultiplier(context.handle, 1.0f / preExposure);
    void* list = native.Value().commands;
    struct {
        IntVec2 colorRectMin;
        IntVec2 renderSize;
        Vec2 jitter;
        bool reset;
    } values{evaluation.colorRectMin, evaluation.renderSize, evaluation.jitter,
             evaluation.reset || context.reset};
    xess_result_t result = XESS_RESULT_ERROR_UNSUPPORTED;
    context.used = true;
    switch (native_.api) {
    case graphics::NativeApi::D3D12: {
        xess_d3d12_execute_params_t params{};
        params.pColorTexture = static_cast<ID3D12Resource*>(color.Value().resource);
        params.pVelocityTexture = static_cast<ID3D12Resource*>(motion.Value().resource);
        params.pDepthTexture = static_cast<ID3D12Resource*>(depth.Value().resource);
        params.pExposureScaleTexture = static_cast<ID3D12Resource*>(exposure.Value().resource);
        params.pResponsivePixelMaskTexture = static_cast<ID3D12Resource*>(mask.Value().resource);
        params.pOutputTexture = static_cast<ID3D12Resource*>(output.Value().resource);
        FillExecution(params, values);
        result = functions_.d3d12Execute(context.handle,
                                         static_cast<ID3D12GraphicsCommandList*>(list), &params);
        break;
    }
    case graphics::NativeApi::Vulkan: {
        xess_vk_execute_params_t params{};
        params.colorTexture = VulkanImage(color.Value(), false);
        params.velocityTexture = VulkanImage(motion.Value(), false);
        params.depthTexture = VulkanImage(depth.Value(), true);
        params.exposureScaleTexture = VulkanImage(exposure.Value(), false);
        params.responsivePixelMaskTexture = VulkanImage(mask.Value(), false);
        params.outputTexture = VulkanImage(output.Value(), false);
        FillExecution(params, values);
        result = functions_.vkExecute(context.handle, static_cast<VkCommandBuffer>(list), &params);
        break;
    }
    case graphics::NativeApi::D3D11:
    case graphics::NativeApi::Metal:
    case graphics::NativeApi::None:
        break;
    }

    commands.EndNativeCommands();
    // 평가한 프레임의 제출은 이보다 크다(그 프레임 EndFrame이 이 pass 뒤에 제출한다 — 해제 검사는
    // 그 제출 뒤 프레임에서 한다, ReleaseFinished).
    context.lastUse = pass.Device().LastSubmittedFence(graphics::QueueKind::Graphics);
    if (XeSSFailed(result)) {
        Fail(context, "record its upscale", XeSSResultCode(result));
        return;
    }

    context.reset = false;
}

void IntelXeSSUpscaler::RetireView(render::ViewId view) noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        if (contexts_[index - 1]->view == view) {
            RetireContext(index - 1);
        }
    }
}

void IntelXeSSUpscaler::RetireSceneView(render::RenderSceneId scene, render::ViewId view) noexcept {
    const usize index = FindContext(scene, view);
    if (index != contexts_.Size()) {
        RetireContext(index);
    }
}

void IntelXeSSUpscaler::ReleaseAll() noexcept {
    // 렌더러 Close는 lane 장치 idle 앞이다(RenderLane::CloseResources) — 마지막 프레임이 아직
    // context를 쓸 수 있어 먼저 기다린다(XeSS는 GPU 작업이 끝난 뒤에만 지운다).
    if (!contexts_.IsEmpty() || !pending_.IsEmpty()) {
        if (auto idle = device_->WaitIdle(); !idle) {
            Log::Warning(LogIntelXeSS,
                         "Renderer XeSS could not wait for the device before destroying its "
                         "contexts: {Error}",
                         ErrorCodeName(idle.Error()));
        }
    }

    for (UniquePtr<Context>& context : contexts_) {
        if (context->handle != nullptr) {
            DestroyHandle(context->handle);
        }
    }

    for (UniquePtr<Context>& context : pending_) {
        if (context->handle != nullptr) {
            DestroyHandle(context->handle);
        }
    }

    contexts_.Clear();
    pending_.Clear();
    inputPasses_.Reset();
}

void IntelXeSSUpscaler::TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept {
    (void)retired;
    // 렌더러는 그래프를 기록하기 전에 부른다 — 지난 그래프는 끝났다(세대를 넘긴다).
    ++generation_;
    ReleaseFinished();
}

} // namespace rocks::xess
