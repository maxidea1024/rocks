#include <Renderer/RuntimeVirtualTextureFeedback.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/VirtualTextureGpu.h>
#include <Renderer/VirtualTextureSampling.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

Result<RuntimeVirtualTextureFeedbackTarget>
MakeTarget(RenderGraph& graph, GraphTexture texture,
           const VirtualTextureFeedbackConstants& constants) noexcept {
    using ResultType = Result<RuntimeVirtualTextureFeedbackTarget>;
    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    viewDesc.mipCount = 1;
    auto view = graph.CreateTextureView(texture, viewDesc);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    auto block = graph.CreateConstants(
        Span<const uint8>(reinterpret_cast<const uint8*>(&constants), sizeof(constants)),
        VirtualTextureFeedbackConstantsName);
    if (!block) {
        return ResultType::Failure(block.Error());
    }

    RuntimeVirtualTextureFeedbackTarget target;
    target.texture = texture;
    target.board = view.Value();
    target.constants = block.Value();
    return ResultType::Success(target);
}

} // namespace

bool WritesVirtualTextureFeedback(const graphics::DeviceCaps& caps,
                                  const material::MaterialShaderTraitsFixed& traits,
                                  const shader::ShaderFormatFacts& format,
                                  uint32 otherStorageImages) noexcept {
    if (!VirtualTextureFeedbackPassNeeded(traits, format) || !caps.features.pixelStores) {
        return false;
    }

    // 색 대상은 형식이 허락하는 만큼 모두 쓴다고 본다. 픽셀 단계의 storage buffer도 같은 상한에
    // 들지만 피드백이 없는 퍼뮤테이션과 수가 같고, 셰이더를 열기 전에는 알 수 없어 세지 않는다.
    const uint64 images = uint64{otherStorageImages} + 1;
    const uint32 outputs = caps.limits.pixelOutputs;
    return caps.limits.pixel.storageImages >= images &&
           (outputs == graphics::NotApplicableLimit ||
            outputs >= format.limits.renderTargets + images);
}

bool VirtualTextureFeedbackNeedsDepthPass(const graphics::DeviceCaps& caps,
                                          const material::MaterialShaderTraitsFixed& traits,
                                          const shader::ShaderFormatFacts& format) noexcept {
    // 깊이를 내는 셰이더는 시험을 앞당기지 않는다.
    return traits.usesOpacityMask && !traits.usesPdo &&
           WritesVirtualTextureFeedback(caps, traits, format, 0);
}

void RuntimeVirtualTextureFeedback::BeginGraph(uint64 frame) noexcept {
    CloseScene();
    if (hasGraph_ && graphFrame_ == frame) {
        return;
    }

    hasGraph_ = true;
    graphFrame_ = frame;
    empty_ = RuntimeVirtualTextureFeedbackTarget{};
    // 고른 view가 없을 때 받은 것도 앞 그래프의 것이다.
    current_ = RuntimeVirtualTextureFeedbackTarget{};
    // 모든 장면이 성공한 프레임 뒤에야 다음 실패를 새로 알린다.
    isFailureReported_ = isFailureReported_ && hasFailed_;
    hasFailed_ = false;
}

void RuntimeVirtualTextureFeedback::OpenScene(const SceneGpuFrame& frame,
                                              const RenderSceneId& scene,
                                              Span<const IntVec2> renderSizes,
                                              VirtualTextureGpu& textures) noexcept {
    CloseScene();
    if (auto prepared = textures.PrepareFeedback(frame, scene, renderSizes); !prepared) {
        hasFailed_ = true;
        if (!isFailureReported_) {
            isFailureReported_ = true;
            Log::Error(LogRenderer,
                       "The virtual texture feedback of scene {Scene} could not be prepared "
                       "({Error}); its virtual textures load no new pages until it can",
                       scene.index, ErrorCodeName(prepared.Error()));
        }

        return;
    }

    textures_ = &textures;
    scene_ = scene;
}

void RuntimeVirtualTextureFeedback::CloseScene() noexcept {
    SelectNone();
    textures_ = nullptr;
    scene_ = RenderSceneId{};
}

void RuntimeVirtualTextureFeedback::SelectView(usize view) noexcept {
    if (view_ == view) {
        return;
    }

    view_ = view;
    current_ = RuntimeVirtualTextureFeedbackTarget{};
}

void RuntimeVirtualTextureFeedback::SelectNone() noexcept {
    SelectView(NoView);
}

Result<RuntimeVirtualTextureFeedbackTarget>
RuntimeVirtualTextureFeedback::Current(RenderGraph& graph) noexcept {
    using ResultType = Result<RuntimeVirtualTextureFeedbackTarget>;
    if (!current_.board.IsNull()) {
        return ResultType::Success(current_);
    }

    VirtualTextureFeedbackBinding binding;
    if (textures_ != nullptr && view_ != NoView) {
        binding = textures_->Feedback(scene_, view_);
    }

    auto target =
        binding.board.IsNull() ? Empty(graph) : MakeTarget(graph, binding.board, binding.constants);
    if (!target) {
        return target;
    }

    current_ = target.Value();
    current_.isWritten = !binding.board.IsNull();
    return ResultType::Success(current_);
}

Result<RuntimeVirtualTextureFeedbackTarget>
RuntimeVirtualTextureFeedback::Empty(RenderGraph& graph) noexcept {
    using ResultType = Result<RuntimeVirtualTextureFeedbackTarget>;
    if (!empty_.board.IsNull()) {
        return ResultType::Success(empty_);
    }

    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, "EmptyVirtualTextureFeedback");
    if (!texture) {
        return ResultType::Failure(texture.Error());
    }

    auto target = MakeTarget(graph, texture.Value(), VirtualTextureFeedbackConstants{});
    if (target) {
        empty_ = target.Value();
    }

    return target;
}

} // namespace rocks::render
