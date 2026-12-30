#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// RenderSceneSubsystem이 가상 텍스처 볼륨을 받는 곳이다(Docs/Design/VirtualTexture 5.3절).
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneVirtualTexture{"WorldIntegration.RenderScene"};

// 만든 목록을 렌더러가 받기 전에 바꾸면 그 변경을 보낸 것으로 잘못 안다.
void CheckVirtualTextureVolumesOpen(const RenderSceneConnection* connection) noexcept {
    if (connection != nullptr && connection->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneVirtualTexture,
                   "A virtual texture volume was changed between BuildFrame and Commit");
    }
}

} // namespace

Result<void> RenderSceneSubsystem::RegisterVirtualTextureVolume(ObjectHandle volume) noexcept {
    return virtualTextureVolumeComponents_.TryPushBack(volume);
}

void RenderSceneSubsystem::UnregisterVirtualTextureVolume(ObjectHandle volume) noexcept {
    for (usize index = 0; index < virtualTextureVolumeComponents_.Size(); ++index) {
        if (virtualTextureVolumeComponents_[index] == volume) {
            (void)virtualTextureVolumeComponents_.TryRemoveAt(index, 1);
            return;
        }
    }
}

Result<render::RenderVirtualTextureVolumeId> RenderSceneSubsystem::AddVirtualTextureVolume(
    const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
    if (connection_ == nullptr) {
        return Result<render::RenderVirtualTextureVolumeId>::Failure(ErrorCode::NotReady);
    }

    CheckVirtualTextureVolumesOpen(connection_);
    return virtualTextureVolumes_.Add(desc);
}

void RenderSceneSubsystem::UpdateVirtualTextureVolume(
    render::RenderVirtualTextureVolumeId id,
    const render::RenderVirtualTextureVolumeDesc& desc) noexcept {
    if (id.IsNull()) {
        return;
    }

    CheckVirtualTextureVolumesOpen(connection_);
    virtualTextureVolumes_.Update(id, desc);
}

void RenderSceneSubsystem::RemoveVirtualTextureVolume(
    render::RenderVirtualTextureVolumeId id) noexcept {
    if (id.IsNull()) {
        return;
    }

    CheckVirtualTextureVolumesOpen(connection_);
    virtualTextureVolumes_.Remove(id);
}

void RenderSceneSubsystem::InvalidateVirtualTexture(
    render::RenderVirtualTextureVolumeId id, const Box<double>& world,
    render::VirtualTextureInvalidatePriority priority) noexcept {
    CheckVirtualTextureVolumesOpen(connection_);
    virtualTextureVolumes_.Invalidate(id, world, priority);
}

void RenderSceneSubsystem::InvalidateAllVirtualTexture(
    render::RenderVirtualTextureVolumeId id,
    render::VirtualTextureInvalidatePriority priority) noexcept {
    CheckVirtualTextureVolumesOpen(connection_);
    virtualTextureVolumes_.InvalidateAll(id, priority);
}

Result<SharedPtr<render::VirtualTexturePreload>> RenderSceneSubsystem::RequestVirtualTexturePreload(
    render::RenderVirtualTextureVolumeId id, const Box<double>& world, uint32 level) noexcept {
    CheckVirtualTextureVolumesOpen(connection_);
    return virtualTextureVolumes_.RequestPreload(id, world, level);
}

} // namespace rocks
