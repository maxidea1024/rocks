#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderNotices.h>
#include <RenderBase/RenderTargetResource.h>

namespace rocks::render {

namespace {

inline constexpr LogCategory LogRenderTargetResource{"RenderBase.RenderTarget"};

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

} // namespace rocks::render
