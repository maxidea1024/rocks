#include "MetalFXUpscaler.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/NativeInterop.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/UpscalerComputePass.h>
#include <Renderer/ViewResolution.h>

#include "MetalFXFactory.h"
#include "MetalFXLog.h"

// Apple MetalFX temporal scaler 어댑터다(Docs/Design/Renderer 50.8b절 UP6c).
namespace rocks::metalfx {

namespace {

TraceScopeName MetalFXEvaluatePassName("Renderer.MetalFXEvaluate");

// 출력은 렌더러 장면 색 형식이다(RendererSceneColorFormat — FSR·DLSS·XeSS와 같다).
constexpr graphics::PixelFormat MetalFXOutputFormat = graphics::PixelFormat::RGBA16Float;
// 반투명 화소의 반응 mask 값이다. MetalFX는 1을 "이력을 버린다"로 읽으므로 FSR 값(0.9)이면 정지
// 화면에서도 반투명 윤곽이 render 해상도로 깨지고 깜박인다. 움직이는 반투명의 잔상을 줄일 만큼만
// 준다.
constexpr float MetalFXReactiveValue = 0.25f;
// 장치에 물을 수 없는 macOS 13의 최대 배율이다.
constexpr float MetalFXFallbackMaxScale = 2.0f;
constexpr NSUInteger DepthTexelBytes = 4;

// MetalFX는 1×1 R16Float 노출만 받는다. 엔진 노출은 RGBA32Float의 R이다.
constexpr const char* ExposureShaderSource = R"msl(
#include <metal_stdlib>
using namespace metal;

kernel void RocksMetalFXExposure(texture2d<float, access::read> source [[texture(0)]],
                                 texture2d<float, access::write> target [[texture(1)]]) {
    target.write(float4(source.read(uint2(0)).r, 0.0, 0.0, 0.0), uint2(0));
}
)msl";

id<MTLTexture> NativeTextureOf(const graphics::NativeTexture& texture) noexcept {
    return static_cast<id<MTLTexture>>(texture.view);
}

NSUInteger Extent(int32 value) noexcept {
    return static_cast<NSUInteger>(value);
}

MTLSize SizeOf(IntVec2 size) noexcept {
    return MTLSizeMake(Extent(size.x), Extent(size.y), 1);
}

} // namespace

// 평가 pass 람다가 가리키는 프레임 값이다(그래프 arena).
struct MetalFXUpscaler::Evaluation {
    MetalFXUpscaler* self = nullptr;
    Context* context = nullptr;
    render::GraphTexture color;
    render::GraphTexture depth;
    render::GraphTexture motion;
    render::GraphTexture exposure;
    render::GraphTexture mask;
    render::GraphTexture output;
    IntVec2 colorRectMin;
    IntVec2 renderSize;
    IntVec2 outputSize;
    Vec2 jitter;
    float preExposure = 1.0f;
    bool reset = false;
};

// 기록 때 얻은 native 텍스처다(없는 것은 nil).
struct MetalFXUpscaler::Textures {
    id<MTLTexture> color = nil;
    id<MTLTexture> depth = nil;
    id<MTLTexture> motion = nil;
    id<MTLTexture> exposure = nil;
    id<MTLTexture> mask = nil;
    id<MTLTexture> output = nil;
};

Result<UniquePtr<render::TemporalUpscalerAdapter>>
CreateMetalFXUpscaler(Allocator& allocator, graphics::Device& device) noexcept {
    using ResultType = Result<UniquePtr<render::TemporalUpscalerAdapter>>;
    auto made = UniquePtr<MetalFXUpscaler>::TryMake(allocator, allocator, device);
    if (!made) {
        return ResultType::Failure(made.Error());
    }

    made.Value()->Initialize();
    return ResultType::Success(Move(made.Value()));
}

MetalFXUpscaler::MetalFXUpscaler(Allocator& allocator, graphics::Device& device) noexcept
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
    // Apple 문서는 알파와 직교 투영을 약속하지 않는다.
    caps_.propagatesAlpha = false;
    caps_.orthographic = false;
}

MetalFXUpscaler::~MetalFXUpscaler() = default;

void MetalFXUpscaler::Initialize() noexcept {
    auto native = device_->GetNativeDevice();
    if (!native || native.Value().api != graphics::NativeApi::Metal) {
        Log::Info(LogMetalFX, "Apple MetalFX is unsupported: the graphics device is not Metal");
        return;
    }

    metal_ = static_cast<id<MTLDevice>>(native.Value().device);
    if (![MTLFXTemporalScalerDescriptor supportsDevice:metal_]) {
        Log::Info(LogMetalFX,
                  "Apple MetalFX is unsupported: the GPU has no MetalFX temporal scaler");
        return;
    }

    @autoreleasepool {
        NSError* error = nil;
        id<MTLLibrary> library =
            [metal_ newLibraryWithSource:[NSString stringWithUTF8String:ExposureShaderSource]
                                 options:nil
                                   error:&error];
        id<MTLFunction> function = [library newFunctionWithName:@"RocksMetalFXExposure"];
        if (function != nil) {
            exposurePipeline_.Adopt([metal_ newComputePipelineStateWithFunction:function
                                                                          error:&error]);
        }

        [function release];
        [library release];
        if (exposurePipeline_.Get() == nil) {
            const char* detail = [[error localizedDescription] UTF8String];
            Log::Error(LogMetalFX,
                       "Apple MetalFX is unsupported: the exposure shader failed: {Detail}",
                       detail != nullptr ? detail : "unknown");
            return;
        }
    }

    maxScale_ = MetalFXFallbackMaxScale;
    if (@available(macOS 14.0, *)) {
        maxScale_ = [MTLFXTemporalScalerDescriptor supportedInputContentMaxScaleForDevice:metal_];
    }

    if (!(maxScale_ >= 1.0f)) {
        maxScale_ = 1.0f;
    }

    // 반응 mask는 반투명 앞 장면 색을 읽는다(공용 반응 mask).
    if (@available(macOS 14.4, *)) {
        caps_.needsPreTranslucencyColor = true;
    }

    caps_.minFraction = 1.0f / maxScale_;
    caps_.maxFraction = 1.0f;
    caps_.supported = true;
    Log::Info(LogMetalFX, "Apple MetalFX temporal scaler is available (scale up to {Scale})",
              maxScale_);
}

render::TemporalUpscalerMethod MetalFXUpscaler::Method() const noexcept {
    return render::TemporalUpscalerMethod::MetalFx;
}

render::UpscalerCaps MetalFXUpscaler::QueryCaps(const graphics::DeviceCaps& caps) const noexcept {
    (void)caps;
    return caps_;
}

Result<render::UpscalePlan>
MetalFXUpscaler::Configure(const render::UpscaleConfig& config) const noexcept {
    render::ScaledViewRect rect;
    if (!(config.fraction >= caps_.minFraction && config.fraction <= caps_.maxFraction) ||
        !render::ScaleViewRect(IntVec2(0, 0), config.outputSize, config.fraction, rect)) {
        Log::Error(LogMetalFX,
                   "Renderer MetalFX needs an output size and a fraction in [{Min}, 1] (fraction "
                   "{Fraction})",
                   caps_.minFraction, config.fraction);
        return Result<render::UpscalePlan>::Failure(ErrorCode::InvalidArgument);
    }

    render::UpscalePlan plan;
    plan.renderSize = rect.size;
    plan.fraction = config.fraction;
    return Result<render::UpscalePlan>::Success(plan);
}

usize MetalFXUpscaler::FindContext(render::RenderSceneId scene,
                                   render::ViewId view) const noexcept {
    for (usize index = 0; index < contexts_.Size(); ++index) {
        if (contexts_[index]->scene == scene && contexts_[index]->view == view) {
            return index;
        }
    }

    return contexts_.Size();
}

void MetalFXUpscaler::Fail(Context& context, const char* what) noexcept {
    if (!context.failureLogged) {
        context.failureLogged = true;
        Log::Error(LogMetalFX,
                   "Renderer MetalFX could not {What} (render {Width}x{Height}, output "
                   "{OutputWidth}x{OutputHeight}); the upscaled image of this view is undefined",
                   what, context.renderSize.x, context.renderSize.y, context.outputSize.x,
                   context.outputSize.y);
    }
}

void MetalFXUpscaler::RetireContext(usize index) noexcept {
    // 기록 대기 pass가 이 context를 가리킬 수 있으므로 객체째 옮긴다(주소가 같다).
    if (!pending_.TryPushBack(Move(contexts_[index]))) {
        Log::Error(LogMetalFX, "Renderer MetalFX could not queue a view's context for release; it "
                               "stays until the renderer closes");
        return;
    }

    (void)contexts_.TryRemoveAtSwap(index);
}

void MetalFXUpscaler::ReleaseFinished() noexcept {
    for (usize index = pending_.Size(); index > 0; --index) {
        const Context& context = *pending_[index - 1];
        if (!context.queued || context.queuedGeneration != generation_) {
            (void)pending_.TryRemoveAtSwap(index - 1);
        }
    }
}

Result<render::GraphTexture>
MetalFXUpscaler::AddPasses(render::RenderGraph& graph, render::PipelineCache& cache,
                           const render::UpscaleInputs& inputs) noexcept {
    using ResultType = Result<render::GraphTexture>;
    if (!caps_.supported) {
        if (!unsupportedLogged_) {
            unsupportedLogged_ = true;
            Log::Error(LogMetalFX, "Renderer MetalFX was asked to upscale but is unsupported");
        }

        return ResultType::Failure(ErrorCode::Unsupported);
    }

    if (inputs.color.IsNull() || inputs.depth.IsNull() || inputs.engineShaders == nullptr ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0) {
        Log::Error(LogMetalFX, "Renderer MetalFX needs scene color, depth, the engine shaders and "
                               "a render and output size");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // render 크기는 비율을 반올림한 값이라 축마다 1픽셀 모자랄 수 있다.
    if (static_cast<float>(inputs.renderSize.x + 1) * maxScale_ <
            static_cast<float>(inputs.outputSize.x) ||
        static_cast<float>(inputs.renderSize.y + 1) * maxScale_ <
            static_cast<float>(inputs.outputSize.y) ||
        inputs.renderSize.x > inputs.outputSize.x || inputs.renderSize.y > inputs.outputSize.y) {
        Log::Error(LogMetalFX,
                   "Renderer MetalFX render size {RenderX}x{RenderY} is outside the supported "
                   "scale (up to {Scale}) of the output size {OutputX}x{OutputY}",
                   inputs.renderSize.x, inputs.renderSize.y, maxScale_, inputs.outputSize.x,
                   inputs.outputSize.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.colorRectMin.x < 0 || inputs.colorRectMin.y < 0 ||
        inputs.colorExtent.x < inputs.colorRectMin.x + inputs.renderSize.x ||
        inputs.colorExtent.y < inputs.colorRectMin.y + inputs.renderSize.y) {
        Log::Error(LogMetalFX,
                   "Renderer MetalFX view rectangle ({X}, {Y}) {Width}x{Height} is outside the "
                   "scene texture {ExtentX}x{ExtentY}",
                   inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.renderSize.x,
                   inputs.renderSize.y, inputs.colorExtent.x, inputs.colorExtent.y);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    ReleaseFinished();
    usize index = FindContext(inputs.scene, inputs.view);
    if (index == contexts_.Size()) {
        auto made = UniquePtr<Context>::TryMake(*allocator_);
        if (!made || !contexts_.TryPushBack(Move(made.Value()))) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        contexts_[index]->scene = inputs.scene;
        contexts_[index]->view = inputs.view;
    }

    Context& context = *contexts_[index];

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

    render::GraphTexture mask;
    if (caps_.needsPreTranslucencyColor) {
        mask = inputs.reactiveMask;
        if (mask.IsNull() && !inputs.preTranslucencyColor.IsNull()) {
            render::UpscalerInputPasses::ReactiveInputs reactiveInputs;
            reactiveInputs.preTranslucencyColor = inputs.preTranslucencyColor;
            reactiveInputs.color = inputs.color;
            reactiveInputs.rectMin = inputs.colorRectMin;
            reactiveInputs.renderSize = inputs.renderSize;
            reactiveInputs.extent = inputs.colorExtent;
            reactiveInputs.reactiveValue = MetalFXReactiveValue;
            auto made = inputPasses_.AddReactiveMask(graph, cache, set, reactiveInputs);
            if (!made) {
                return ResultType::Failure(made.Error());
            }

            mask = made.Value();
        }
    }

    auto output = render::CreateUpscalerTexture(graph, static_cast<uint32>(inputs.outputSize.x),
                                                static_cast<uint32>(inputs.outputSize.y),
                                                MetalFXOutputFormat, "MetalFXOutput");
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
    record.outputSize = inputs.outputSize;
    record.jitter = inputs.jitter;
    record.preExposure = inputs.preExposure > 0.0f ? inputs.preExposure : 1.0f;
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
    auto added = graph.AddPass(MetalFXEvaluatePassName, render::GraphPassKind::Compute,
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

bool MetalFXUpscaler::OpenScaler(Context& context, const Evaluation& evaluation,
                                 const Textures& textures) noexcept {
    const MTLPixelFormat color = [textures.color pixelFormat];
    const MTLPixelFormat motion = [textures.motion pixelFormat];
    const MTLPixelFormat output = [textures.output pixelFormat];
    const bool hasMask = textures.mask != nil;
    const bool same = context.renderSize == evaluation.renderSize &&
                      context.outputSize == evaluation.outputSize && context.colorFormat == color &&
                      context.motionFormat == motion && context.outputFormat == output &&
                      context.hasMask == hasMask;
    if (same && (context.scaler.Get() != nil || context.openFailed)) {
        return context.scaler.Get() != nil;
    }

    // 앞 프레임이 쓰는 객체는 그 command buffer가 붙들고 있다.
    context.scaler.Reset();
    context.depthTransfer.Reset();
    context.depth.Reset();
    context.color.Reset();
    context.mask.Reset();
    context.output.Reset();
    context.renderSize = evaluation.renderSize;
    context.outputSize = evaluation.outputSize;
    context.colorFormat = color;
    context.motionFormat = motion;
    context.outputFormat = output;
    context.hasMask = hasMask;
    context.failureLogged = false;
    context.reset = true;

    MTLFXTemporalScalerDescriptor* desc = [[MTLFXTemporalScalerDescriptor alloc] init];
    [desc setInputWidth:Extent(evaluation.renderSize.x)];
    [desc setInputHeight:Extent(evaluation.renderSize.y)];
    [desc setOutputWidth:Extent(evaluation.outputSize.x)];
    [desc setOutputHeight:Extent(evaluation.outputSize.y)];
    [desc setColorTextureFormat:color];
    [desc setDepthTextureFormat:MTLPixelFormatDepth32Float];
    [desc setMotionTextureFormat:motion];
    [desc setOutputTextureFormat:output];
    [desc setAutoExposureEnabled:NO];
    if (hasMask) {
        if (@available(macOS 14.4, *)) {
            [desc setReactiveMaskTextureEnabled:YES];
            [desc setReactiveMaskTextureFormat:[textures.mask pixelFormat]];
        }
    }

    context.scaler.Adopt([desc newTemporalScalerWithDevice:metal_]);
    [desc release];
    context.openFailed = context.scaler.Get() == nil;
    if (context.openFailed) {
        Fail(context, "create a temporal scaler");
        return false;
    }

    return true;
}

id<MTLTexture> MetalFXUpscaler::OwnTexture(ObjectRef<id<MTLTexture>>& ref, MTLPixelFormat format,
                                           IntVec2 size, MTLTextureUsage usage) noexcept {
    if (ref.Get() == nil) {
        MTLTextureDescriptor* desc =
            [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                               width:Extent(size.x)
                                                              height:Extent(size.y)
                                                           mipmapped:NO];
        [desc setStorageMode:MTLStorageModePrivate];
        [desc setUsage:usage];
        ref.Adopt([metal_ newTextureWithDescriptor:desc]);
    }

    return ref.Get();
}

id<MTLTexture> MetalFXUpscaler::FitInput(id<MTLCommandBuffer> commands, id<MTLTexture> source,
                                         IntVec2 origin, IntVec2 size, MTLTextureUsage usage,
                                         ObjectRef<id<MTLTexture>>& ref) noexcept {
    if (origin == IntVec2(0, 0) && [source width] == Extent(size.x) &&
        [source height] == Extent(size.y) && ([source usage] & usage) == usage) {
        return source;
    }

    id<MTLTexture> target = OwnTexture(ref, [source pixelFormat], size, usage);
    id<MTLBlitCommandEncoder> blit = target != nil ? [commands blitCommandEncoder] : nil;
    if (blit == nil) {
        return nil;
    }

    [blit copyFromTexture:source
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:MTLOriginMake(Extent(origin.x), Extent(origin.y), 0)
               sourceSize:SizeOf(size)
                toTexture:target
         destinationSlice:0
         destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    return target;
}

id<MTLTexture> MetalFXUpscaler::FitDepth(id<MTLCommandBuffer> commands, Context& context,
                                         id<MTLTexture> source, IntVec2 origin) noexcept {
    const IntVec2 size = context.renderSize;
    const MTLTextureUsage usage = [context.scaler.Get() depthTextureUsage];
    if ([source pixelFormat] == MTLPixelFormatDepth32Float) {
        return FitInput(commands, source, origin, size, usage, context.depth);
    }

    // 스텐실이 든 깊이는 깊이만 버퍼로 뽑아 Depth32Float로 옮긴다.
    if ([source pixelFormat] != MTLPixelFormatDepth32Float_Stencil8) {
        return nil;
    }

    const NSUInteger rowBytes = Extent(size.x) * DepthTexelBytes;
    const NSUInteger imageBytes = rowBytes * Extent(size.y);
    if (context.depthTransfer.Get() == nil) {
        context.depthTransfer.Adopt([metal_ newBufferWithLength:imageBytes
                                                        options:MTLResourceStorageModePrivate]);
    }

    id<MTLBuffer> transfer = context.depthTransfer.Get();
    id<MTLTexture> target = OwnTexture(context.depth, MTLPixelFormatDepth32Float, size, usage);
    id<MTLBlitCommandEncoder> blit =
        transfer != nil && target != nil ? [commands blitCommandEncoder] : nil;
    if (blit == nil) {
        return nil;
    }

    [blit copyFromTexture:source
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(Extent(origin.x), Extent(origin.y), 0)
                      sourceSize:SizeOf(size)
                        toBuffer:transfer
               destinationOffset:0
          destinationBytesPerRow:rowBytes
        destinationBytesPerImage:imageBytes
                         options:MTLBlitOptionDepthFromDepthStencil];
    [blit copyFromBuffer:transfer
               sourceOffset:0
          sourceBytesPerRow:rowBytes
        sourceBytesPerImage:imageBytes
                 sourceSize:SizeOf(size)
                  toTexture:target
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    return target;
}

id<MTLTexture> MetalFXUpscaler::FitExposure(id<MTLCommandBuffer> commands, Context& context,
                                            id<MTLTexture> source) noexcept {
    id<MTLTexture> target = OwnTexture(context.exposure, MTLPixelFormatR16Float, IntVec2(1, 1),
                                       MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    id<MTLComputeCommandEncoder> compute = target != nil ? [commands computeCommandEncoder] : nil;
    if (compute == nil) {
        return nil;
    }

    [compute setComputePipelineState:exposurePipeline_.Get()];
    [compute setTexture:source atIndex:0];
    [compute setTexture:target atIndex:1];
    [compute dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
    [compute endEncoding];
    return target;
}

const char* MetalFXUpscaler::Record(id<MTLCommandBuffer> commands, const Evaluation& evaluation,
                                    const Textures& textures) noexcept {
    Context& context = *evaluation.context;
    id<MTLFXTemporalScaler> scaler = context.scaler.Get();
    id<MTLTexture> color =
        FitInput(commands, textures.color, evaluation.colorRectMin, evaluation.renderSize,
                 [scaler colorTextureUsage], context.color);
    id<MTLTexture> depth = FitDepth(commands, context, textures.depth, evaluation.colorRectMin);
    if (color == nil || depth == nil) {
        return "prepare its color and depth inputs";
    }

    if (([textures.motion usage] & [scaler motionTextureUsage]) != [scaler motionTextureUsage]) {
        return "use the motion texture (its usage is not enough)";
    }

    id<MTLTexture> exposure =
        textures.exposure != nil ? FitExposure(commands, context, textures.exposure) : nil;
    if (textures.exposure != nil && exposure == nil) {
        return "prepare its exposure input";
    }

    if (textures.mask != nil) {
        if (@available(macOS 14.4, *)) {
            id<MTLTexture> mask =
                FitInput(commands, textures.mask, evaluation.colorRectMin, evaluation.renderSize,
                         [scaler reactiveTextureUsage], context.mask);
            if (mask == nil) {
                return "prepare its reactive mask input";
            }

            [scaler setReactiveMaskTexture:mask];
        }
    }

    // 엔진 출력이 MetalFX가 요구하는 용도를 다 갖지 않으면 어댑터 텍스처에 쓰고 옮긴다.
    const MTLTextureUsage outputUsage = [scaler outputTextureUsage];
    const bool direct = ([textures.output usage] & outputUsage) == outputUsage &&
                        [textures.output storageMode] == MTLStorageModePrivate;
    id<MTLTexture> output =
        direct ? textures.output
               : OwnTexture(context.output, context.outputFormat, context.outputSize, outputUsage);
    if (output == nil) {
        return "create its output texture";
    }

    [scaler setColorTexture:color];
    [scaler setDepthTexture:depth];
    [scaler setMotionTexture:textures.motion];
    [scaler setExposureTexture:exposure];
    [scaler setOutputTexture:output];
    [scaler setInputContentWidth:Extent(evaluation.renderSize.x)];
    [scaler setInputContentHeight:Extent(evaluation.renderSize.y)];
    [scaler setPreExposure:evaluation.preExposure];
    // MetalFX jitter는 화소 중심 − 표본 자리다(WWDC22 10103). Rocks jitter는 그림을 (아래가 +인)
    // 화소로 그만큼 옮기므로 같은 값이다.
    [scaler setJitterOffsetX:evaluation.jitter.x];
    [scaler setJitterOffsetY:evaluation.jitter.y];
    // 준비한 motion은 (이전 − 현재) viewport UV다 → render 화소(MetalFX도 현재 → 이전).
    [scaler setMotionVectorScaleX:static_cast<float>(evaluation.renderSize.x)];
    [scaler setMotionVectorScaleY:static_cast<float>(evaluation.renderSize.y)];
    [scaler setDepthReversed:YES];
    [scaler setReset:evaluation.reset || context.reset];
    [scaler encodeToCommandBuffer:commands];
    // 실행이 끝날 때까지 scaler를 붙든다(block 사본이 retain한다).
    [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
      (void)scaler;
    }];

    // 다음 프레임까지 그래프 텍스처를 붙들지 않는다.
    [scaler setColorTexture:nil];
    [scaler setDepthTexture:nil];
    [scaler setMotionTexture:nil];
    [scaler setExposureTexture:nil];
    [scaler setOutputTexture:nil];
    if (@available(macOS 14.4, *)) {
        [scaler setReactiveMaskTexture:nil];
    }

    if (!direct) {
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        if (blit == nil) {
            return "copy its output";
        }

        [blit copyFromTexture:output toTexture:textures.output];
        [blit endEncoding];
    }

    context.reset = false;
    return nullptr;
}

void MetalFXUpscaler::Evaluate(render::GraphPassContext& pass,
                               const Evaluation& evaluation) noexcept {
    Context& context = *evaluation.context;
    context.queued = false;
    graphics::CommandContext& commands = pass.Commands();
    bool complete = true;
    const auto nativeOf = [&](render::GraphTexture texture) noexcept -> id<MTLTexture> {
        if (texture.IsNull()) {
            return nil;
        }

        auto native = commands.GetNativeTexture(pass.Texture(texture));
        complete = complete && native.IsOk();
        return native ? NativeTextureOf(native.Value()) : nil;
    };

    Textures textures;
    textures.color = nativeOf(evaluation.color);
    textures.depth = nativeOf(evaluation.depth);
    textures.motion = nativeOf(evaluation.motion);
    textures.exposure = nativeOf(evaluation.exposure);
    textures.mask = nativeOf(evaluation.mask);
    textures.output = nativeOf(evaluation.output);
    if (!complete) {
        Fail(context, "read its native textures");
        return;
    }

    @autoreleasepool {
        if (!OpenScaler(context, evaluation, textures)) {
            return;
        }

        auto native = commands.BeginNativeCommands();
        if (!native) {
            Fail(context, "open the native command buffer");
            return;
        }

        const char* failure = Record(static_cast<id<MTLCommandBuffer>>(native.Value().commands),
                                     evaluation, textures);
        commands.EndNativeCommands();
        if (failure != nullptr) {
            Fail(context, failure);
        }
    }
}

void MetalFXUpscaler::RetireView(render::ViewId view) noexcept {
    for (usize index = contexts_.Size(); index > 0; --index) {
        if (contexts_[index - 1]->view == view) {
            RetireContext(index - 1);
        }
    }
}

void MetalFXUpscaler::RetireSceneView(render::RenderSceneId scene, render::ViewId view) noexcept {
    const usize index = FindContext(scene, view);
    if (index != contexts_.Size()) {
        RetireContext(index);
    }
}

void MetalFXUpscaler::ReleaseAll() noexcept {
    contexts_.Clear();
    pending_.Clear();
    inputPasses_.Reset();
}

void MetalFXUpscaler::TakeRetiredHandles(Array<render::RenderHandle>& retired) noexcept {
    (void)retired;
    // 렌더러는 그래프를 기록하기 전에 부른다 — 지난 그래프는 끝났다(세대를 넘긴다).
    ++generation_;
    ReleaseFinished();
}

} // namespace rocks::metalfx
