#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/RenderNotices.h>
#include <RenderBase/RenderTargetResource.h>

namespace rocks::render {

namespace {

inline constexpr LogCategory LogRenderTargetResource{"RenderBase.RenderTarget"};

// lane 처리기가 내놓은 엔진 렌더 자원이다(없으면 null).
EngineRenderResources* LaneResources(const RenderLaneContext& context) noexcept {
    RenderLaneProcessor* processor = context.Processor();
    return processor != nullptr ? processor->EngineResources() : nullptr;
}

Result<void> GenerateRenderTargetMips(graphics::Device& device, EngineRenderResources& resources,
                                      graphics::TextureHandle texture,
                                      const RenderTargetMipGeneration& generation) noexcept {
    auto pipelines = resources.UtilityPipelines();
    if (!pipelines) {
        return Result<void>::Failure(pipelines.Error());
    }

    return GenerateMips(device, *resources.Shaders(), *pipelines.Value(), texture, generation.desc,
                        generation.filter);
}

} // namespace

void CreateRenderTargetOnLane(RenderLaneContext& context, RenderTargetCreation& creation) noexcept {
    graphics::Device& device = context.Device();
    RenderNotice notice;
    notice.handle = creation.handle;
    ErrorCode error = ErrorCode::None;
    auto created = device.CreateTexture(creation.desc, {});
    if (!created) {
        error = created.Error();
    } else if (auto cleared = device.ClearRenderTexture(created.Value(), creation.clearColor);
               !cleared) {
        // 정해지지 않은 내용을 보이지 않는다.
        error = cleared.Error();
        device.Retire(created.Value());
    }

    if (error != ErrorCode::None) {
        if (!context.Handles().MarkFailed(creation.handle, error)) {
            return;
        }

        notice.kind = RenderNoticeKind::ResourceFailed;
        notice.error = error;
        context.Notify(notice);
        return;
    }

    if (!context.Handles().BindTexture(creation.handle, created.Value())) {
        // Retire가 먼저 왔다(handle이 이미 회수 중) — 만든 텍스처를 놓고 통지하지 않는다.
        device.Retire(created.Value());
        return;
    }

    if (creation.desc.mipLevels > 1 && LaneResources(context) == nullptr) {
        Log::Error(LogRenderTargetResource,
                   "The mips of a render target will not follow what is written to it: the render "
                   "lane processor has no engine render resources");
    }

    notice.kind = RenderNoticeKind::ResourceReady;
    context.Notify(notice);
}

void SetTextureSamplerOnLane(RenderLaneContext& context, TextureSamplerChange& change) noexcept {
    auto texture = context.Handles().Texture(change.handle);
    if (!texture) {
        return;
    }

    if (auto changed = context.Device().SetTextureSampler(texture.Value(), change.sampler);
        !changed) {
        Log::Error(LogRenderTargetResource,
                   "The sampler of a render target could not be changed: {Error}; the previous "
                   "sampler stays",
                   ErrorCodeName(changed.Error()));
    }
}

void ClearRenderTargetOnLane(RenderLaneContext& context, RenderTargetClear& clear) noexcept {
    auto texture = context.Handles().Texture(clear.handle);
    if (!texture) {
        return;
    }

    if (auto cleared = context.Device().ClearRenderTexture(texture.Value(), clear.color);
        !cleared) {
        Log::Error(LogRenderTargetResource,
                   "A render target could not be cleared: {Error}; its contents stay",
                   ErrorCodeName(cleared.Error()));
    }
}

void GenerateRenderTargetMipsOnLane(RenderLaneContext& context,
                                    RenderTargetMipGeneration& generation) noexcept {
    EngineRenderResources* resources = LaneResources(context);
    auto texture = context.Handles().Texture(generation.handle);
    if (resources == nullptr || !texture) {
        return;
    }

    auto generated =
        GenerateRenderTargetMips(context.Device(), *resources, texture.Value(), generation);
    if (resources->NoteUtilityResult(EngineUtilityWork::MipGeneration, generation.handle,
                                     generated ? ErrorCode::None : generated.Error())) {
        Log::Error(LogRenderTargetResource,
                   "The mips of a {Format} render target could not be generated: {Error}; they "
                   "keep their old contents",
                   graphics::PixelFormatName(generation.desc.format),
                   ErrorCodeName(generated.Error()));
    }
}

} // namespace rocks::render
