#include <Renderer/UpscalerInputPasses.h>

#include <Core/Diagnostics/Log.h>
#include <RenderBase/ComputeDispatch.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/FsrShaderParameters.h>
#include <RendererShaders/FsrShaderParameters.shaderparams.h>
#include <RendererShaders/FsrShaderTypes.h>

// 외부 업스케일러 공용 입력 준비 pass다(Docs/Design/Renderer 50.7절 UP3d 구현 메모 — 50.6절 UP2d의
// FSR motion 준비·reactive 생성을 FSR·DLSS가 같이 쓴다).
namespace rocks::render {

namespace {

TraceScopeName UpscalerPrepareMotionPassName("Renderer.UpscalerPrepareMotion");
TraceScopeName UpscalerGenerateReactivePassName("Renderer.UpscalerGenerateReactive");

constexpr graphics::PixelFormat UpscalerMotionFormat = graphics::PixelFormat::RG16Float;
constexpr graphics::PixelFormat UpscalerReactiveFormat = graphics::PixelFormat::R8Unorm;
// reactive 생성 값이다(FFX 예제 기본 — scale 1, threshold 0.2, binary 0.9, tonemap·threshold·
// 성분 max 표지, ffx_fsr3upscaler_resources.h FFX_FSR3UPSCALER_AUTOREACTIVEFLAGS_*).
constexpr float UpscalerAutoReactiveScale = 1.0f;
constexpr float UpscalerAutoReactiveThreshold = 0.2f;
constexpr float UpscalerAutoReactiveBinaryValue = 0.9f;
constexpr uint32 UpscalerAutoReactiveApplyTonemap = 1;
constexpr uint32 UpscalerAutoReactiveApplyThreshold = 4;
constexpr uint32 UpscalerAutoReactiveUseComponentsMax = 8;
constexpr uint32 UpscalerAutoReactiveFlags = UpscalerAutoReactiveApplyTonemap |
                                             UpscalerAutoReactiveApplyThreshold |
                                             UpscalerAutoReactiveUseComponentsMax;
static_assert(sizeof(FsrPrepareMotionConstants) <= UpscalerMaxRootBytes,
              "the motion root constants must fit the upscaler pass record");
static_assert(sizeof(FsrGenerateReactiveConstants) <= UpscalerMaxRootBytes,
              "the reactive root constants must fit the upscaler pass record");

template <typename Constants>
Span<const uint8> RootBytes(const Constants& constants) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(Constants));
}

ComputeGroupCount RenderGroups(IntVec2 renderSize) noexcept {
    return GroupCountFor(static_cast<uint32>(renderSize.x), static_cast<uint32>(renderSize.y),
                         FsrTileSize, FsrTileSize);
}

} // namespace

UpscalerInputPasses::UpscalerInputPasses(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> UpscalerInputPasses::Open(ShaderSet& set) noexcept {
    if (set_ == &set && epoch_ == set.Epoch() && motion_.IsOpen() && reactive_.IsOpen()) {
        return Result<void>::Success();
    }

    Reset();
    UpscalerComputePassInfo motion;
    motion.type = &FsrPrepareMotionComputeType;
    motion.layout = &shader::ShaderParameterLayoutOf<FsrPrepareMotionParameters>();
    motion.rootBytes = sizeof(FsrPrepareMotionConstants);
    motion.name = &UpscalerPrepareMotionPassName;
    motion.what = "upscaler prepare motion";
    motion.bindings.writableTextures[0] = "fsrMotionTarget";
    UpscalerComputePassInfo reactive;
    reactive.type = &FsrGenerateReactiveComputeType;
    reactive.layout = &shader::ShaderParameterLayoutOf<FsrGenerateReactiveParameters>();
    reactive.rootBytes = sizeof(FsrGenerateReactiveConstants);
    reactive.name = &UpscalerGenerateReactivePassName;
    reactive.what = "upscaler generate reactive";
    reactive.bindings.writableTextures[0] = "fsrAutoReactiveTarget";
    const shader::ShaderParameterLayout* constants =
        &shader::ShaderParameterLayoutOf<FsrUpscalerConstants>();
    Result<void> opened = motion_.Open(*allocator_, set, motion, constants, missingShadersLogged_);
    if (opened) {
        opened = reactive_.Open(*allocator_, set, reactive, constants, missingShadersLogged_);
    }

    if (!opened) {
        Reset();
        return opened;
    }

    set_ = &set;
    epoch_ = set.Epoch();
    return Result<void>::Success();
}

void UpscalerInputPasses::Reset() noexcept {
    motion_.Reset();
    reactive_.Reset();
    set_ = nullptr;
    epoch_ = 0;
}

Result<GraphTexture> UpscalerInputPasses::AddMotion(RenderGraph& graph, PipelineCache& cache,
                                                    ShaderSet& set,
                                                    const MotionInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (inputs.depth.IsNull() || inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 ||
        inputs.renderSize.x > inputs.textureSize.x || inputs.renderSize.y > inputs.textureSize.y ||
        inputs.rectMin.x < 0 || inputs.rectMin.y < 0) {
        Log::Error(LogRenderer, "Renderer upscaler motion needs depth and a render size within "
                                "the motion texture size");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (auto opened = Open(set); !opened) {
        return ResultType::Failure(opened.Error());
    }

    // velocity가 없는 view의 자리는 1×1 값 0이다(셰이더는 flags로 읽지 않는다).
    GraphTexture velocity = inputs.velocity;
    if (velocity.IsNull()) {
        const float zero[4] = {};
        auto placeholder = CreateUpscalerConstantTexture(
            graph, 1, PostExposureFormat,
            Span<const uint8>(reinterpret_cast<const uint8*>(zero), sizeof(zero)),
            "UpscalerNoVelocity");
        if (!placeholder) {
            return ResultType::Failure(placeholder.Error());
        }

        velocity = placeholder.Value();
    }

    auto motion = CreateUpscalerTexture(graph, static_cast<uint32>(inputs.textureSize.x),
                                        static_cast<uint32>(inputs.textureSize.y),
                                        UpscalerMotionFormat, "UpscalerMotion");
    if (!motion) {
        return motion;
    }

    auto motionWrite = UpscalerWriteView(graph, motion.Value());
    auto* parameters = graph.AllocateParameters<FsrPrepareMotionParameters>();
    if (!motionWrite || parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(parameters->sceneDepth, inputs.depth);
    UpscalerRead(parameters->sceneVelocity, velocity);
    parameters->fsrMotionTarget.view = motionWrite.Value();
    FsrPrepareMotionConstants root;
    root.rect = {inputs.rectMin.x, inputs.rectMin.y, inputs.renderSize.x, inputs.renderSize.y};
    root.flags = {inputs.velocity.IsNull() ? 0u : 1u, 0u, 0u, 0u};
    root.clipToPrevClip = ToShaderMatrix(inputs.clipToPrevClip);
    if (auto added = motion_.Add(graph, cache, GraphConstantBuffer{}, RootBytes(root), parameters,
                                 RenderGroups(inputs.renderSize));
        !added) {
        return ResultType::Failure(added.Error());
    }

    return motion;
}

Result<GraphTexture> UpscalerInputPasses::AddReactiveMask(RenderGraph& graph, PipelineCache& cache,
                                                          ShaderSet& set,
                                                          const ReactiveInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    if (inputs.preTranslucencyColor.IsNull() || inputs.color.IsNull() || inputs.renderSize.x <= 0 ||
        inputs.renderSize.y <= 0 || inputs.rectMin.x < 0 || inputs.rectMin.y < 0 ||
        inputs.extent.x < inputs.rectMin.x + inputs.renderSize.x ||
        inputs.extent.y < inputs.rectMin.y + inputs.renderSize.y) {
        Log::Error(LogRenderer, "Renderer upscaler reactive mask needs both scene colors and a "
                                "view rectangle inside the scene texture");
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    if (auto opened = Open(set); !opened) {
        return ResultType::Failure(opened.Error());
    }

    auto mask = CreateUpscalerTexture(graph, static_cast<uint32>(inputs.extent.x),
                                      static_cast<uint32>(inputs.extent.y), UpscalerReactiveFormat,
                                      "UpscalerAutoReactive");
    if (!mask) {
        return mask;
    }

    // 셰이더는 공통 cbuffer에서 render 크기와 입력 offset만 읽는다(FsrUpscalerCallbacks.rsh).
    FsrUpscalerConstants shared{};
    shared.fsrRenderSize = {inputs.renderSize.x, inputs.renderSize.y};
    shared.fsrInputOffset = {inputs.rectMin.x, inputs.rectMin.y, 0, 0};
    auto constants = graph.CreateConstants(RootBytes(shared), "UpscalerReactiveConstants");
    auto maskWrite = UpscalerWriteView(graph, mask.Value());
    auto* parameters = graph.AllocateParameters<FsrGenerateReactiveParameters>();
    if (!constants || !maskWrite || parameters == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    UpscalerRead(parameters->fsrOpaqueOnly, inputs.preTranslucencyColor);
    UpscalerRead(parameters->fsrInputColor, inputs.color);
    parameters->fsrAutoReactiveTarget.view = maskWrite.Value();
    FsrGenerateReactiveConstants root;
    root.factors = {UpscalerAutoReactiveScale, UpscalerAutoReactiveThreshold,
                    UpscalerAutoReactiveBinaryValue, 0.0f};
    root.flags = {UpscalerAutoReactiveFlags, 0u, 0u, 0u};
    if (auto added = reactive_.Add(graph, cache, constants.Value(), RootBytes(root), parameters,
                                   RenderGroups(inputs.renderSize));
        !added) {
        return ResultType::Failure(added.Error());
    }

    return mask;
}

} // namespace rocks::render
