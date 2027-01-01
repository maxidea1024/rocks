#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <RenderData/RendererFramePacket.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneShaderReadiness.h>
#include <WorldIntegration/Textures/TextureRenderInfo.h>
#include "../Materials/FindMaterialTexture.h"
#include "RenderMaterialHoldList.h"

// 지형 grass map 요청(Docs/Design/Renderer 55.7절 TNR10)의 게임 쪽 몫이다. 렌더러는 packet이 담은
// 상태로 그리므로, 그 상태가 요청한 데이터와 머티리얼의 것인지는 여기서 판정한다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneGrass{"WorldIntegration.RenderScene"};
// 요구를 되풀이하지 않은 텍스처를 놓을 때까지의 BuildFrame 수다. 한 번에 component 몇 개만
// 요청하므로, 같은 머티리얼의 다음 요청이 몇 프레임 뒤에 올 수 있다. 그때마다 내렸다 다시 읽지 않게
// 넉넉히 잡는다.
inline constexpr uint32 FullTextureHoldBuilds = 120;

platform::Atomic<uint32> nextTerrainGrassMapRequest{1};

} // namespace

// --- 장면 서브시스템 ---

Result<uint32>
RenderSceneSubsystem::RequestGrassMap(SlotHandle component,
                                      const SceneTerrainGrassMapRequest& wanted) noexcept {
    if (connection_ == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    const TerrainEntry* entry = FindTerrain(component);
    if (entry == nullptr) {
        return Result<uint32>::Failure(ErrorCode::StaleHandle);
    }

    if (wanted.weightCount > render::TerrainGrassMapMaxWeights) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (connection_->IsBuildOpen()) {
        Log::Fatal(LogRenderSceneGrass,
                   "A terrain grass map was requested between BuildFrame and Commit");
    }

    TerrainGrassMapEntry request(allocator_);
    request.component = component;
    request.wanted = wanted;
    request.verts = entry->desc.numSubsections * entry->desc.subsectionSizeQuads + 1;
    request.valueSerial = entry->valueSerial;
    request.textureSerial = terrainTextureSerial_;
    request.materialRevision = connection_->MaterialRevision(GrassMapMaterial(*entry));
    request.materialVersion = GrassMapMaterialVersion(*entry);
    request.result.request = RenderSceneConnection::NextTerrainGrassMapRequest();
    const uint32 number = request.result.request;
    if (auto added = terrainGrassMaps_.Add(Move(request)); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(number);
}

void RenderSceneSubsystem::CancelGrassMap(uint32 request) noexcept {
    terrainGrassMaps_.Cancel(request);
}

bool RenderSceneSubsystem::TakeGrassMap(SceneTerrainGrassMap& out) noexcept {
    return terrainGrassMaps_.Take(out);
}

const SceneMaterialRef& RenderSceneSubsystem::GrassMapMaterial(const TerrainEntry& entry) noexcept {
    // 둘 다 SetTerrainValues가 확인했다.
    return entry.materials[entry.lodToMaterial[0]];
}

uint64 RenderSceneSubsystem::GrassMapMaterialVersion(const TerrainEntry& entry) const noexcept {
    const SceneMaterialRef& material = GrassMapMaterial(entry);
    const RuntimeMaterialStore::Record* record =
        material.IsRuntime() ? runtimeMaterials_.Find(material.runtime) : nullptr;
    return record != nullptr ? record->version : 0;
}

Result<void>
RenderSceneSubsystem::CheckGrassMapRequest(const TerrainGrassMapEntry& request) noexcept {
    const TerrainEntry* entry = FindTerrain(request.component);
    // 그사이 component를 다시 만들었거나 숨겼을 수 있다. 다시 요청하면 그때의 답이 나온다.
    if (entry == nullptr || entry->valueSerial != request.valueSerial ||
        terrainTextureSerial_ != request.textureSerial ||
        connection_->MaterialRevision(GrassMapMaterial(*entry)) != request.materialRevision ||
        GrassMapMaterialVersion(*entry) != request.materialVersion) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 값이 렌더러에 있거나 이번 packet에 실렸다(실린 값은 Commit 전까지 dirty다).
    const bool isSent = entry->inFlight || (entry->addSent && !entry->dirty);
    if (!isSent) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 화면에 작게 보이거나 보이지 않아도 가장 큰 mip으로 그린다(Renderer 55.7절).
    return connection_->RequireLatestMaterial(GrassMapMaterial(*entry), MissingMips::Fail);
}

Result<void>
RenderSceneSubsystem::BuildTerrainGrassMaps(FrameArena& arena,
                                            render::RendererFramePacket& packet) noexcept {
    // 앞 BuildFrame이 도중에 실패했으면 Commit 없이 여기로 온다.
    terrainGrassMaps_.Commit(false);
    const uint32 waiting = terrainGrassMaps_.WaitingCount();
    if (waiting == 0) {
        return Result<void>::Success();
    }

    auto requests = arena.TryNewArray<render::RenderTerrainGrassMapRequest>(waiting);
    if (!requests) {
        return Result<void>::Failure(requests.Error());
    }

    usize count = 0;
    for (TerrainGrassMapEntry& entry : terrainGrassMaps_.Entries()) {
        if (entry.state != ReadbackRequestState::Waiting) {
            continue;
        }

        if (auto checked = CheckGrassMapRequest(entry); !checked) {
            TerrainGrassMapQueue::Finish(entry, checked.Error());
            continue;
        }

        requests.Value()[count++] = render::RenderTerrainGrassMapRequest{
            entry.result.request, render::RenderTerrainId{entry.component},
            entry.wanted.weightCount, entry.wanted.readsPhysicalMaterial};
        TerrainGrassMapQueue::Load(entry);
    }

    packet.terrainGrassMaps =
        Span<const render::RenderTerrainGrassMapRequest>(requests.Value().Data(), count);
    return Result<void>::Success();
}

bool RenderSceneSubsystem::DeliverTerrainGrassMap(uint32 request, ErrorCode error,
                                                  Span<const uint8> pixels) noexcept {
    return terrainGrassMaps_.Deliver(request, error, pixels);
}

void RenderSceneSubsystem::NoteNoticesLost() noexcept {
    terrainGrassMaps_.FinishSent(ErrorCode::NotReady);
    surfaceMaterialTraces_.FinishSent(ErrorCode::NotReady);
    renderTargets_.Drawing().LoseSent();
}

void RenderSceneSubsystem::LoseDevice() noexcept {
    // grass map을 청한 쪽에는 연결이 떨어진 것과 같다. Destroyed는 지형이 사라졌다는 뜻으로 읽는다.
    terrainGrassMaps_.FinishAll(ErrorCode::NotReady);
    surfaceMaterialTraces_.FinishAll(ErrorCode::Destroyed);
    renderTargets_.Drawing().LoseDevice();
    if (materialHolds_) {
        materialHolds_->LoseDevice();
    }
}

// --- 연결 ---

uint32 RenderSceneConnection::NextTerrainGrassMapRequest() noexcept {
    uint32 request = 0;
    while (request == 0) {
        request = nextTerrainGrassMapRequest.FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }

    return request;
}

Result<void> RenderSceneConnection::RequireLatestMaterial(const SceneMaterialRef& material,
                                                          MissingMips missingMips) noexcept {
    // 아래는 덜 올라온 텍스처를 기다린다. 요구하지 않으면 작게 보이거나 보이지 않는 텍스처를 끝없이
    // 기다린다.
    RequireFullTextures(material);
    auto info = FindLatestMaterial(material);
    return info ? CheckMaterialDrawable(info.Value(), missingMips)
                : Result<void>::Failure(info.Error());
}

Result<MaterialRenderInfo>
RenderSceneConnection::FindLatestMaterial(const SceneMaterialRef& material) const noexcept {
    using Info = Result<MaterialRenderInfo>;
    const Shared* shared = material.IsNull() ? nullptr : materials_.Find(material);
    MaterialRenderInfo info;
    // 런타임 머티리얼은 부모 에셋의 새 판을 기다린다.
    MaterialRenderInfo asset;
    if (shared == nullptr || !FindMaterial(material, info) ||
        !resources_.FindMaterial(LoggedAssetOf(material), asset)) {
        return Info::Failure(ErrorCode::DependencyFailed);
    }

    if (asset.refreshPending) {
        return Info::Failure(ErrorCode::NotReady);
    }

    if (asset.refreshFailed || info.state == MaterialRenderState::Failed) {
        return Info::Failure(ErrorCode::DependencyFailed);
    }

    const bool isSent =
        shared->replaceNeeded ? shared->replaceInFlight : shared->added || shared->addInFlight;
    if (info.state != MaterialRenderState::Ready || !isSent) {
        return Info::Failure(ErrorCode::NotReady);
    }

    if (material.IsRuntime()) {
        if (auto latest = runtimeMaterials_.CheckLatest(material.runtime); !latest) {
            return Info::Failure(latest.Error());
        }
    }

    return Info::Success(info);
}

Result<void> RenderSceneConnection::CheckMaterialDrawable(const MaterialRenderInfo& info,
                                                          MissingMips missingMips) const noexcept {
    if (auto textures = CheckMaterialTextures(info, missingMips); !textures) {
        return textures;
    }

    const RenderSceneShaderReadiness readiness =
        JudgeMaterialShaderReadiness(shaderHost_, info.desc);
    if (IsRenderSceneShaderFatal(readiness)) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return readiness == RenderSceneShaderReadiness::Waiting
               ? Result<void>::Failure(ErrorCode::NotReady)
               : Result<void>::Success();
}

Result<void> RenderSceneConnection::CheckMaterialTextures(const MaterialRenderInfo& info,
                                                          MissingMips missingMips) const noexcept {
    bool failed = false;
    for (usize index = 0; index < info.textureAssets.Size(); ++index) {
        if (index < info.textureErrors.Size() && info.textureErrors[index] != ErrorCode::None) {
            failed = true;
            continue;
        }

        const AssetId asset = info.textureAssets[index];
        if (asset.IsNull()) {
            continue;
        }

        TextureRenderInfo texture;
        const auto find = [&](TextureUserKind kind, TextureRenderInfo& out) noexcept {
            return resources_.FindTexture(asset, kind, out);
        };
        // 올라오는 중인 mip을 기다리지 않으면 화면이 읽는 상태를 본다.
        const TextureUserKind user =
            missingMips == MissingMips::Ignore ? TextureUserKind::Streamed : TextureUserKind::Full;
        const bool isFound = missingMips == MissingMips::UseResident
                                 ? FindMaterialTexture(user, texture, find)
                                 : find(user, texture);
        if (!isFound || texture.refreshing || texture.state == TextureRenderState::Loading ||
            texture.state == TextureRenderState::Uploading) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        // 준비된 텍스처의 칸이 비었으면 차원이 달라져 이 머티리얼이 읽지 못한다. CPU 전용 텍스처는
        // 원래 빈 칸이다.
        const bool isUnread =
            texture.state == TextureRenderState::Ready &&
            (index >= info.desc->textures.Size() || info.desc->textures[index].IsNull());
        failed = failed || texture.refreshFailed || isUnread ||
                 texture.state == TextureRenderState::Failed;
    }

    for (const RuntimeRenderTargetId target : info.renderTargets) {
        if (target.IsNull()) {
            continue;
        }

        TextureRenderInfo texture;
        if (!resources_.FindTexture(target, TextureUserKind::Full, texture) ||
            texture.state == TextureRenderState::Uploading) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        failed = failed || texture.state == TextureRenderState::Failed;
    }

    return failed ? Result<void>::Failure(ErrorCode::DependencyFailed) : Result<void>::Success();
}

void RenderSceneConnection::RequireFullTextures(const SceneMaterialRef& material) noexcept {
    MaterialRenderInfo info;
    if (material.IsNull() || !FindMaterial(material, info) ||
        info.state != MaterialRenderState::Ready) {
        return;
    }

    for (const AssetId& asset : info.textureAssets) {
        if (asset.IsNull()) {
            continue;
        }

        FullTextureHold* held = nullptr;
        for (FullTextureHold& hold : fullTextureHolds_) {
            held = hold.texture == asset ? &hold : held;
        }

        if (held != nullptr) {
            held->idleBuilds = 0;
            continue;
        }

        // 자리를 먼저 잡는다. 잡지 못하면 다음 요구가 다시 한다.
        if (fullTextureHolds_.TryEnsureCapacity(fullTextureHolds_.Size() + 1) &&
            UseTexture(asset)) {
            (void)fullTextureHolds_.TryPushBack({asset, 0});
        }
    }
}

void RenderSceneConnection::ReleaseFullTextures(bool all) noexcept {
    for (usize index = fullTextureHolds_.Size(); index-- > 0;) {
        FullTextureHold& hold = fullTextureHolds_[index];
        if (!all && ++hold.idleBuilds <= FullTextureHoldBuilds) {
            continue;
        }

        UnuseTexture(hold.texture);
        (void)fullTextureHolds_.TryRemoveAtSwap(index);
    }
}

uint64 RenderSceneConnection::MaterialRevision(const SceneMaterialRef& material) const noexcept {
    MaterialRenderInfo asset;
    return !material.IsNull() && resources_.FindMaterial(LoggedAssetOf(material), asset)
               ? asset.revision
               : 0;
}

void RenderSceneConnection::DeliverResults(Span<const render::RenderNotice> notices) noexcept {
    for (const render::RenderNotice& notice : notices) {
        if (notice.kind != render::RenderNoticeKind::ReadbackReady) {
            continue;
        }

        if (render::RenderTargetDrawTag draw;
            render::DecodeRenderTargetDrawTag(notice.value, draw)) {
            DeliverTargetDraw(notice, draw);
            continue;
        }

        render::TerrainGrassMapTag grass;
        render::SurfaceMaterialTraceTag trace;
        const bool isGrass = render::DecodeTerrainGrassMapTag(notice.value, grass);
        if (!isGrass && !render::DecodeSurfaceMaterialTraceTag(notice.value, trace)) {
            continue;
        }

        // 취소한 요청의 결과도 가져와 lane의 자리를 비운다. 실패한 통지에는 가져갈 것이 없다.
        const ErrorCode drawn = isGrass ? grass.error : trace.error;
        ErrorCode error = notice.error != ErrorCode::None ? notice.error : drawn;
        render::RenderBlob pixels;
        if (notice.error == ErrorCode::None) {
            auto taken = lane_.TakeReadback(notice.frame);
            if (taken) {
                pixels = Move(taken.Value());
            } else if (error == ErrorCode::None) {
                error = taken.Error();
            }
        }

        for (RenderSceneSubsystem* world : worlds_) {
            const bool isTaken =
                isGrass ? world->DeliverTerrainGrassMap(grass.request, error, pixels.View())
                        : world->DeliverSurfaceMaterialTrace(trace.request, error, pixels.View());
            if (isTaken) {
                break;
            }
        }
    }

    // 버린 통지에 결과가 있었을 수 있다. 다시 요청하게 한다.
    const uint64 dropped = lane_.Notices().Dropped();
    if (dropped != noticesDropped_) {
        noticesDropped_ = dropped;
        for (RenderSceneSubsystem* world : worlds_) {
            world->NoteNoticesLost();
        }
    }

    // 장치를 잃으면 lane이 packet을 버리고 결과를 보내지 않는다.
    if (lane_.IsDeviceLost()) {
        for (RenderSceneSubsystem* world : worlds_) {
            world->LoseDevice();
        }
    }

    // 끝난 그리기의 done은 World를 연결에서 떼거나 새로 더할 수 있다.
    for (usize index = 0; index < worlds_.Size(); ++index) {
        worlds_[index]->RenderTargets().Drawing().RunFinished();
    }
}

bool RenderSceneConnection::HasRenderTargetDraws() const noexcept {
    for (const RenderSceneSubsystem* world : worlds_) {
        const RenderTargetDrawing& drawing = world->RenderTargets().Drawing();
        if (drawing.IsBusy() || drawing.HasGroups()) {
            return true;
        }
    }

    return false;
}

void RenderSceneConnection::DeliverTargetDraw(const render::RenderNotice& notice,
                                              const render::RenderTargetDrawTag& draw) noexcept {
    // 결과는 tag에 다 있다. lane의 빈 자리만 비운다. 통지가 결과를 보관하지 못한 오류여도 tag는
    // 그대로다.
    if (notice.error == ErrorCode::None) {
        (void)lane_.TakeReadback(notice.frame);
    }

    for (RenderSceneSubsystem* world : worlds_) {
        if (world->RenderTargets().Drawing().Deliver(draw.number, draw.error, draw.isWritten)) {
            return;
        }
    }
}

} // namespace rocks
