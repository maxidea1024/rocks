#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderBase/CookedTexture.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 장면 연결이 내용 없이 만드는 lane 텍스처와, 그것으로 만든 라이트맵 atlas다(Docs/Design/Ignis
// 14.20.6절 — 굽는 중의 미리보기). atlas는 제거가 받아들여진 뒤의 lane 마커에서 텍스처를 놓는다.
namespace rocks {

namespace {

constexpr LogCategory LogRenderSceneLaneTextures{"WorldIntegration.RenderScene"};

} // namespace

Result<render::RenderHandle>
RenderSceneConnection::CreateEmptyLaneTexture(const graphics::TextureDesc& desc) noexcept {
    auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!handle) {
        return handle;
    }

    render::CookedTextureUpload upload;
    upload.handle = handle.Value();
    upload.desc = desc;
    upload.desc.deferredContents = true;
    if (auto posted = lane_.PostResource(Move(upload), &render::CreateCookedTextureOnLane);
        !posted) {
        (void)lane_.Retire(handle.Value());
        return Result<render::RenderHandle>::Failure(posted.Error());
    }

    return handle;
}

render::RenderResourceState
RenderSceneConnection::LaneTextureState(render::RenderHandle texture) const noexcept {
    const auto state = lane_.Handles().State(texture);
    return state ? state.Value() : render::RenderResourceState::Retired;
}

Result<render::RenderLightmapAtlasId>
RenderSceneConnection::AllocateLightmapAtlas(const render::RenderLightmapAtlasDesc& desc) noexcept {
    using Allocated = Result<render::RenderLightmapAtlasId>;
    if (desc.coefficients.IsNull() || desc.width == 0 || desc.height == 0) {
        return Allocated::Failure(ErrorCode::InvalidArgument);
    }

    auto slot = Allocate(lightmapAtlasSlots_);
    if (!slot) {
        return Allocated::Failure(slot.Error());
    }

    LaneLightmapAtlas atlas;
    atlas.slot = slot.Value();
    atlas.desc = desc;
    if (auto pushed = laneAtlases_.TryPushBack(atlas); !pushed) {
        Free(lightmapAtlasSlots_, atlas.slot);
        return Allocated::Failure(pushed.Error());
    }

    return Allocated::Success(render::RenderLightmapAtlasId{atlas.slot});
}

void RenderSceneConnection::RetireLightmapAtlas(render::RenderLightmapAtlasId atlas) noexcept {
    if (buildOpen_) {
        Log::Fatal(LogRenderSceneLaneTextures, "RenderSceneConnection::RetireLightmapAtlas called "
                                               "between BuildFrame and Commit");
    }

    for (usize index = 0; index < laneAtlases_.Size(); ++index) {
        const LaneLightmapAtlas& found = laneAtlases_[index];
        if (found.slot != atlas.slot) {
            continue;
        }

        Retiring entry;
        entry.kind = RetiringKind::LaneLightmapAtlas;
        entry.laneAtlas = found.desc;
        entry.slot = found.slot;
        entry.removeNeeded = found.added;
        (void)laneAtlases_.TryRemoveAtSwap(index);
        if (!entry.removeNeeded) {
            Free(lightmapAtlasSlots_, entry.slot);
            ReleaseResource(entry);
            return;
        }

        if (!releases_.TryPushBack(entry)) {
            Log::Fatal(LogRenderSceneLaneTextures,
                       "Render scene could not queue a lightmap atlas removal");
        }

        return;
    }
}

void RenderSceneConnection::RetireLaneAtlasTextures(
    const render::RenderLightmapAtlasDesc& desc) noexcept {
    const render::RenderTextureRef textures[] = {desc.coefficients, desc.skyOcclusion,
                                                 desc.staticShadow};
    for (const render::RenderTextureRef& texture : textures) {
        if (!texture.IsNull()) {
            RetireLaneTexture(render::RenderHandle{texture.slot});
        }
    }
}

} // namespace rocks
