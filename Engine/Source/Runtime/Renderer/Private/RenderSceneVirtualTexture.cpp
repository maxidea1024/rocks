#include <Core/Diagnostics/Log.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VirtualTextureDamage.h>

// 게임이 부른 가상 텍스처의 다시 그리기와 미리 부르기다(Docs/Design/VirtualTexture 8.3–8.4절).
namespace rocks::render {

namespace {

void ReportUnknownVolume(const char* command, RenderVirtualTextureVolumeId id) noexcept {
    Log::Error(LogRenderer,
               "Render virtual texture {Command} ignored: volume {Index}:{Generation} is not live",
               command, id.slot.index, id.slot.generation);
}

} // namespace

void RenderScene::ApplyVirtualTextureRequests(const SceneChangeList& changes) noexcept {
    VirtualTextureDamage& damage = virtualTextureRows_.Damage();
    for (const RenderVirtualTextureInvalidate& request : changes.virtualTextureInvalidates) {
        const RenderVirtualTextureVolumeDesc* const volume =
            virtualTextureVolumes_.Find(request.volume);
        if (volume == nullptr) {
            ReportUnknownVolume("invalidate", request.volume);
            continue;
        }

        const bool high = request.priority == VirtualTextureInvalidatePriority::High;
        if (request.everything) {
            damage.AddAll(volume->texture, high);
        } else {
            damage.Add(Span<const RenderVirtualTextureId>(&volume->texture, 1), request.world,
                       high);
        }
    }

    // 취소한 것이 자리를 차지하지 않게 한다.
    for (usize index = virtualTexturePreloads_.Size(); index > 0; --index) {
        if (!virtualTexturePreloads_[index - 1].source->IsWaiting()) {
            (void)virtualTexturePreloads_.TryRemoveAt(index - 1);
        }
    }

    for (const RenderVirtualTexturePreload& request : changes.virtualTexturePreloads) {
        const RenderVirtualTextureVolumeDesc* const volume =
            virtualTextureVolumes_.Find(request.volume);
        if (volume == nullptr) {
            ReportUnknownVolume("preload", request.volume);
            request.source->Fail(ErrorCode::NotFound);
            continue;
        }

        if (virtualTexturePreloads_.Size() >= MaxPendingVirtualTexturePreloads) {
            request.source->Fail(ErrorCode::CapacityExceeded);
            continue;
        }

        if (auto added = virtualTexturePreloads_.TryPushBack(VirtualTexturePreloadRequest{
                volume->texture, request.world, request.level, request.source});
            !added) {
            request.source->Fail(added.Error());
        }
    }
}

void RenderScene::FailVirtualTexturePreloads(ErrorCode error) noexcept {
    for (const VirtualTexturePreloadRequest& request : virtualTexturePreloads_) {
        request.source->Fail(error);
    }

    virtualTexturePreloads_.Clear();
}

} // namespace rocks::render
