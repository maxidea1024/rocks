#include <WorldIntegration/Rendering/RenderSceneLightmapPreview.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/DeviceTypes.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneVolumeLightmaps.h>

#include "LightmapPreviewSettings.h"

namespace rocks {

namespace render_scene_lightmap_preview_cpp {

inline constexpr LogCategory LogRenderLightmapPreview{"WorldIntegration.RenderScene"};

// 계수 텍스처는 위 절반이 색, 아래 절반이 방향이다.
inline constexpr uint32 Halves = 2;
inline constexpr usize SkyTexelBytes = sizeof(Color);
static_assert(render::RenderLightmapCoefficientCount == Halves);

graphics::TextureDesc MakeTextureDesc(uint32 width, uint32 height,
                                      graphics::PixelFormat format) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = format;
    return desc;
}

} // namespace render_scene_lightmap_preview_cpp

RenderSceneLightmapPreview::RenderSceneLightmapPreview(Allocator& allocator) noexcept
    : atlases_(allocator), levels_(allocator), blocked_(allocator), lightAnswers_(allocator),
      scratch_(allocator) {
}

RenderSceneLightmapPreview::~RenderSceneLightmapPreview() noexcept {
    // 연결을 뗄 때 Clear가 이미 비웠다.
    ROCKS_ASSERT(atlases_.IsEmpty());
}

bool RenderSceneLightmapPreview::Prepare(LightmapPreview* source, RenderSceneConnection& connection,
                                         RenderSceneVolumeLightmaps& volumes) noexcept {
    using namespace render_scene_lightmap_preview_cpp;
    const bool wasShown = isShown_;
    const uint64 serial = source != nullptr ? source->Serial() : 0;
    const bool isReplaced = serial != serial_;
    if (isReplaced) {
        ReleaseAtlases(connection);
        serial_ = serial;
        error_ = ErrorCode::None;
        if (source != nullptr) {
            // 새 텍스처의 내용은 정해지지 않았으므로 빈 자리까지 모두 올린다.
            source->MarkAllChanged();
        }
    }

    if (source == nullptr) {
        volumes.PreparePreview(nullptr, connection);
        return wasShown;
    }

    bool isReady = false;
    if (error_ == ErrorCode::None) {
        const Result<bool> prepared = PrepareImages(*source, connection);
        isReady = prepared && prepared.Value();
        if (!prepared) {
            error_ = prepared.Error();
            ReleaseAtlases(connection);
            Log::Warning(LogRenderLightmapPreview,
                         "The lightmaps of the bake in progress cannot be shown ({Error})",
                         ErrorCodeName(error_));
        }
    }

    const bool isUsable = error_ == ErrorCode::None;
    volumes.PreparePreview(isUsable ? source->Volume() : SharedPtr<const LightmapPreviewVolume>{},
                           connection);
    // 볼륨은 켤 때만 기다린다. 켜진 뒤에 처음 온 볼륨을 기다리면 World 전체가 꺼졌다 켜진다.
    isShown_ = isReady && !source->IsHidden() && (isShown_ || volumes.IsPreviewSettled());
    volumes.UsePreview(isShown_);
    NoteDisplay(*source);
    return wasShown != isShown_ || (wasShown && isReplaced);
}

Result<bool> RenderSceneLightmapPreview::PrepareImages(LightmapPreview& source,
                                                       RenderSceneConnection& connection) noexcept {
    const usize atlasCount = source.Desc().atlases.Size();
    if (levels_.IsEmpty()) {
        if (auto copied = levels_.TryAppend(source.Desc().levels.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    if (blocked_.Size() != source.Desc().entries.Size()) {
        if (auto sized = blocked_.TryResize(source.Desc().entries.Size()); !sized) {
            return Result<bool>::Failure(sized.Error());
        }
    }

    // 한 프레임에 하나씩 만든다. 큰 텍스처 여럿을 한꺼번에 만들면 화면이 멈춘다.
    if (atlases_.Size() < atlasCount) {
        if (auto created = CreateNextAtlas(source, connection); !created) {
            return Result<bool>::Failure(created.Error());
        }
    }

    Result<bool> finished = FinishAtlases(source, connection);
    if (!finished) {
        return finished;
    }

    if (atlases_.Size() < atlasCount) {
        return Result<bool>::Success(false);
    }

    if (!isInitialSeen_ && source.IsInitialComplete()) {
        isInitialSeen_ = true;
        uploadStart_ = source.PassedBlocks();
    }

    Upload(source, connection);
    isUploaded_ = isUploaded_ ||
                  (isInitialSeen_ && (source.ChangedBlocks() == 0 ||
                                      source.PassedBlocks() - uploadStart_ >= source.BlockCount()));
    return Result<bool>::Success(isUploaded_ && finished.Value());
}

Result<void>
RenderSceneLightmapPreview::CreateNextAtlas(const LightmapPreview& source,
                                            RenderSceneConnection& connection) noexcept {
    using namespace render_scene_lightmap_preview_cpp;
    if (auto reserved = atlases_.TryReserve(source.Desc().atlases.Size()); !reserved) {
        return reserved;
    }

    const LightmapPreviewDesc::AtlasSize size = source.Desc().atlases[atlases_.Size()];
    auto coefficients = connection.CreateEmptyLaneTexture(
        MakeTextureDesc(size.width, size.height * Halves, graphics::PixelFormat::RGBA16Float));
    if (!coefficients) {
        return Result<void>::Failure(coefficients.Error());
    }

    Atlas atlas;
    atlas.coefficients = coefficients.Value();
    // 자리를 미리 잡아 실패하지 않는다. 먼저 적어 두면 아래가 실패해도 ReleaseAtlases가 놓는다.
    (void)atlases_.TryPushBack(atlas);
    if (!source.Desc().hasSkyOcclusion) {
        return Result<void>::Success();
    }

    auto skyOcclusion = connection.CreateEmptyLaneTexture(
        MakeTextureDesc(size.width, size.height, graphics::PixelFormat::RGBA8Unorm));
    if (!skyOcclusion) {
        return Result<void>::Failure(skyOcclusion.Error());
    }

    atlases_[atlases_.Size() - 1].skyOcclusion = skyOcclusion.Value();
    return Result<void>::Success();
}

Result<bool> RenderSceneLightmapPreview::FinishAtlases(const LightmapPreview& source,
                                                       RenderSceneConnection& connection) noexcept {
    bool isFinished = true;
    for (usize index = 0; index < atlases_.Size(); ++index) {
        Atlas& atlas = atlases_[index];
        if (!atlas.id.IsNull()) {
            continue;
        }

        const render::RenderResourceState coefficients =
            connection.LaneTextureState(atlas.coefficients);
        const render::RenderResourceState skyOcclusion =
            atlas.skyOcclusion.IsNull() ? render::RenderResourceState::Ready
                                        : connection.LaneTextureState(atlas.skyOcclusion);
        if (coefficients == render::RenderResourceState::Failed ||
            skyOcclusion == render::RenderResourceState::Failed) {
            return Result<bool>::Failure(ErrorCode::DependencyFailed);
        }

        if (coefficients != render::RenderResourceState::Ready ||
            skyOcclusion != render::RenderResourceState::Ready) {
            isFinished = false;
            continue;
        }

        const LightmapPreviewDesc::AtlasSize size = source.Desc().atlases[index];
        render::RenderLightmapAtlasDesc desc;
        desc.coefficients = render::RenderTextureRef{atlas.coefficients.slot};
        desc.skyOcclusion = render::RenderTextureRef{atlas.skyOcclusion.slot};
        desc.width = size.width;
        desc.height = size.height;
        auto id = connection.AllocateLightmapAtlas(desc);
        if (!id) {
            return Result<bool>::Failure(id.Error());
        }

        atlas.id = id.Value();
    }

    return Result<bool>::Success(isFinished);
}

void RenderSceneLightmapPreview::Upload(LightmapPreview& source,
                                        RenderSceneConnection& connection) noexcept {
    using namespace render_scene_lightmap_preview_cpp;
    const usize texelBytes = LightmapPreview::CoefficientTexelBytes * Halves +
                             (source.Desc().hasSkyOcclusion ? SkyTexelBytes : 0);
    const uint64 budget = lightmap_preview_settings::UploadBytes();
    LightmapPreviewRegion region;
    for (uint64 sent = 0; sent < budget && source.TakeChanged(region);
         sent += region.TexelCount() * texelBytes) {
        if (!UploadRegion(source, region, connection)) {
            source.ReturnChanged(region);
            uploadStart_ = source.PassedBlocks();
            return;
        }

        hasNewTexels_ = hasNewTexels_ || isShown_;
    }
}

Result<void> RenderSceneLightmapPreview::UploadRegion(const LightmapPreview& source,
                                                      const LightmapPreviewRegion& region,
                                                      RenderSceneConnection& connection) noexcept {
    using namespace render_scene_lightmap_preview_cpp;
    const usize texels = region.TexelCount();
    if (auto sized = scratch_.TryResize(texels * LightmapPreview::CoefficientTexelBytes); !sized) {
        return sized;
    }

    const Atlas& atlas = atlases_[region.atlas];
    const uint32 atlasHeight = source.Desc().atlases[region.atlas].height;
    for (uint32 half = 0; half < Halves; ++half) {
        source.CopyCoefficients(region, half, scratch_.View());
        const graphics::TextureRegion2D target{region.x, region.y + half * atlasHeight,
                                               region.width, region.height};
        if (auto updated = connection.UpdateLaneTextureRegion(
                atlas.coefficients, 0, target,
                static_cast<uint64>(region.width) * LightmapPreview::CoefficientTexelBytes,
                scratch_.View());
            !updated) {
            return updated;
        }
    }

    if (atlas.skyOcclusion.IsNull()) {
        return Result<void>::Success();
    }

    const Span<uint8> sky(scratch_.Data(), texels * SkyTexelBytes);
    source.CopySkyOcclusion(region, sky);
    return connection.UpdateLaneTextureRegion(
        atlas.skyOcclusion, 0,
        graphics::TextureRegion2D{region.x, region.y, region.width, region.height},
        static_cast<uint64>(region.width) * SkyTexelBytes, sky);
}

void RenderSceneLightmapPreview::ReleaseAtlases(RenderSceneConnection& connection) noexcept {
    for (const Atlas& atlas : atlases_) {
        if (!atlas.id.IsNull()) {
            connection.RetireLightmapAtlas(atlas.id);
            continue;
        }

        connection.RetireLaneTexture(atlas.coefficients);
        if (!atlas.skyOcclusion.IsNull()) {
            connection.RetireLaneTexture(atlas.skyOcclusion);
        }
    }

    atlases_.Reset();
    levels_.Reset();
    blocked_.Reset();
    lightAnswers_.Reset();
    scratch_.Reset();
    blockedEntries_ = 0;
    isInitialSeen_ = false;
    isUploaded_ = false;
    hasNewTexels_ = false;
    isShown_ = false;
}

void RenderSceneLightmapPreview::Clear(LightmapPreview* source,
                                       RenderSceneConnection& connection) noexcept {
    ReleaseAtlases(connection);
    if (source != nullptr && source->Serial() == serial_) {
        source->NoteDisplay(LightmapPreviewDisplay{});
    }

    serial_ = 0;
    error_ = ErrorCode::None;
}

void RenderSceneLightmapPreview::NoteDisplay(LightmapPreview& source) const noexcept {
    LightmapPreviewDisplay display;
    display.isShown = isShown_;
    display.blockedEntries = isShown_ ? blockedEntries_ : 0;
    display.error = error_;
    source.NoteDisplay(display);
}

const RenderSceneLightmapPreview::LightAnswer*
RenderSceneLightmapPreview::FindAnswer(const LightBakeKey& light) const noexcept {
    const auto isBefore = [](const LightAnswer& left, const LightBakeKey& right) noexcept {
        return LightBakeKeyLess(left.light, right);
    };
    const usize at = algo::LowerBound(lightAnswers_.View(), light, isBefore);
    return at < lightAnswers_.Size() && lightAnswers_[at].light == light ? &lightAnswers_[at]
                                                                         : nullptr;
}

void RenderSceneLightmapPreview::KeepAnswer(const LightBakeKey& light, bool isBaked) noexcept {
    const auto isBefore = [](const LightAnswer& left, const LightBakeKey& right) noexcept {
        return LightBakeKeyLess(left.light, right);
    };
    const usize at = algo::LowerBound(lightAnswers_.View(), light, isBefore);
    (void)lightAnswers_.TryInsert(LightAnswer{light, isBaked}, at);
}

bool RenderSceneLightmapPreview::Find(const LightmapPreview& source, const LightBakeKey& key,
                                      uint32 lod, uint32 texCoordIndex,
                                      RenderSceneInstanceLighting& out) const noexcept {
    out = RenderSceneInstanceLighting{};
    const usize index = source.FindEntry(key, lod);
    if (index >= source.Desc().entries.Size()) {
        return false;
    }

    if (blocked_[index]) {
        return true;
    }

    const LightmapPreviewEntry& entry = source.Desc().entries[index];
    out.serial = InstanceSerialBit | serial_;
    out.isBaked = true;
    out.desc.atlas = atlases_[entry.atlas].id;
    out.desc.texCoordIndex = texCoordIndex;
    out.desc.coordinateScaleBias = entry.coordinateScaleBias;
    for (uint32 half = 0; half < render::RenderLightmapCoefficientCount; ++half) {
        out.desc.scaleVectors[half] = source.Desc().scaleVectors[half];
        out.desc.addVectors[half] = source.Desc().addVectors[half];
    }

    return true;
}

} // namespace rocks

#endif
