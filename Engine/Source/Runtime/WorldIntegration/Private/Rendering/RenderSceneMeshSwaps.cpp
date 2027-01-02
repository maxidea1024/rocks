#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// LOD만 바뀐 메시를 장면의 행을 둔 채 바꾼다(Docs/Design/EngineRuntime 30.9.7절). 새 프리미티브는
// packet이 받아들여질 때까지 id를 갖지 않는다. 그동안 옛 프리미티브가 이동과 선택을 받는다.
namespace rocks {

namespace {

// 경로 추적 view가 있을 때 끝난 교체를 모으며 쥐는 Prepare 수의 상한이다.
constexpr uint32 MaxHeldFrames = 120;

} // namespace

bool RenderSceneSubsystem::CanSwapMesh(const Primitive& primitive) const noexcept {
    if (!primitive.canRestorePredecessor || primitive.predecessor == NoPrimitive) {
        return false;
    }

    const Primitive& drawn = primitives_[primitive.predecessor];
    return drawn.addSent && !drawn.sceneMesh && !primitive.sceneMesh &&
           drawn.mesh.asset == primitive.mesh.asset && drawn.mesh.version == primitive.mesh.version;
}

void RenderSceneSubsystem::StartMeshSwap(Primitive& primitive) noexcept {
    primitive.state = PrimitiveState::Swapping;
    if (primitive.placementSeen == 0) {
        (void)NotePlacement(primitive);
    }

    primitive.lighting = FindLighting(primitive);
    // 이동은 옛 프리미티브가 싣는다.
    primitive.transformDirty = false;
    primitive.velocityReset = false;
}

void RenderSceneSubsystem::SettleMeshSwaps() noexcept {
    for (Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Swapping) {
            continue;
        }

        // 옛 인스턴스의 구운 조명이 바뀌었으면 물려받을 행이 없다. 빼고 넣는다.
        if (!CanSwapMesh(primitive)) {
            primitive.meshPrepare.Cancel();
            if (!AssignInstance(primitive)) {
                primitive.state = PrimitiveState::Pending;
            }

            continue;
        }

        if (!IsInLeavingLevel(primitive.component)) {
            primitive.lighting = FindLighting(primitive);
        }

        primitive.meshPrepare.Settle();
    }
}

bool RenderSceneSubsystem::HoldsMeshSwaps() const noexcept {
    bool isPathTraced = false;
    for (const MeshLodView& view : lodViews_) {
        isPathTraced = isPathTraced || view.isPathTraced;
    }

    if (!isPathTraced) {
        return false;
    }

    bool isWaiting = false;
    uint32 oldest = 0;
    for (const Primitive& primitive : primitives_) {
        // 스킨 메시는 모으지 않는다. 움직이는 자세가 이미 쌓은 그림을 지운다.
        if (primitive.state == PrimitiveState::Swapping &&
            primitive.kind != render::RenderInstanceKind::SkinnedMesh) {
            isWaiting = isWaiting || !primitive.meshPrepare.IsDone();
            oldest = math::Max(oldest, primitive.meshPrepare.DoneFrames());
        }
    }

    return isWaiting && oldest <= MaxHeldFrames;
}

bool RenderSceneSubsystem::AwaitsSkinPose(const Primitive& primitive) const noexcept {
    const Result<bool> awaits = world_->With<SkinnedMeshComponent>(
        primitive.component, [&primitive](SkinnedMeshComponent& component) noexcept {
            // 구한 적이 없는 메시는 기준 자세로 그린다.
            return component.HasSkinningFrame() &&
                   static_cast<uint32>(component.SkinningLod()) != primitive.mesh.lod;
        });
    return awaits && awaits.Value();
}

render::RenderInstanceId RenderSceneSubsystem::RowOf(const Primitive& primitive) const noexcept {
    return primitive.swapInFlight ? primitives_[primitive.predecessor].instance
                                  : primitive.instance;
}

usize RenderSceneSubsystem::MarkMeshSwaps() noexcept {
    for (Primitive& primitive : primitives_) {
        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
        primitive.meshPrepare.Mark(false);
    }

    lodPreloads_.ForEach([this](const ObjectHandle& component,
                                SkinnedLodPreload& preload) noexcept {
        // 이 packet이 빼는 행에는 맡기지 않는다. 다음 Prepare가 새 행으로 맡긴다.
        const Primitive* drawn = DrawnPrimitiveOf(component);
        const bool keepsRow = drawn != nullptr && drawn->addSent && !drawn->removeInFlight &&
                              drawn->instance == preload.prepareRow;
        preload.meshPrepare.Mark(preload.awaitsPrepare && keepsRow && IsPreloadSendable(preload));
    });

    // view가 없으면 렌더러가 준비를 판정하지 않는다. 끊길 그림도 없으므로 바로 바꾼다.
    const bool prepares = !lodViews_.IsEmpty();
    const bool holds = HoldsMeshSwaps();
    usize count = 0;
    for (Primitive& primitive : primitives_) {
        // 렌더러가 모르는 메시나 머티리얼을 가리키면 요청은 실패하고 교체는 행을 뺀다.
        if (primitive.state != PrimitiveState::Swapping || !IsSendable(primitive)) {
            continue;
        }

        // 스킨 메시는 컴포넌트가 LOD를 바꾸기 전에 준비했다(PreloadSkinnedLod). 새 LOD의 자세가
        // 올 때까지 옛 인스턴스를 그린다.
        const bool isSkinned = primitive.kind == render::RenderInstanceKind::SkinnedMesh;
        if (isSkinned && AwaitsSkinPose(primitive)) {
            continue;
        }

        if (isSkinned || !prepares || (primitive.meshPrepare.IsDone() && !holds)) {
            primitive.swapInFlight = true;
            primitives_[primitive.predecessor].swapOutInFlight = true;
            ++count;
            continue;
        }

        primitive.meshPrepare.Mark(true);
    }

    return count;
}

Result<void> RenderSceneSubsystem::BuildMeshPrepares(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    usize count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.meshPrepare.IsInFlight() ? 1u : 0u;
    }

    lodPreloads_.ForEach([&count](const ObjectHandle&, const SkinnedLodPreload& preload) noexcept {
        count += preload.meshPrepare.IsInFlight() ? 1u : 0u;
    });

    auto entries = arena.TryNewArray<render::RenderInstanceMeshPrepare>(count);
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    usize index = 0;
    for (Primitive& primitive : primitives_) {
        if (!primitive.meshPrepare.IsInFlight()) {
            continue;
        }

        auto materials = arena.TryNewArray<render::RenderMaterialId>(primitive.materialIds.Size());
        if (!materials) {
            return Result<void>::Failure(materials.Error());
        }

        for (usize section = 0; section < primitive.materialIds.Size(); ++section) {
            materials.Value()[section] = primitive.materialIds[section];
        }

        const render::RenderInstanceId row = primitives_[primitive.predecessor].instance;
        if (auto built = primitive.meshPrepare.Build(allocator_, row, primitive.meshId,
                                                     materials.Value(), entries.Value()[index]);
            !built) {
            return built;
        }

        ++index;
    }

    Result<void> built = Result<void>::Success();
    lodPreloads_.ForEach([&](const ObjectHandle&, SkinnedLodPreload& preload) noexcept {
        if (!built || !preload.meshPrepare.IsInFlight()) {
            return;
        }

        auto materials = arena.TryNewArray<render::RenderMaterialId>(preload.materials.Size());
        if (!materials) {
            built = Result<void>::Failure(materials.Error());
            return;
        }

        for (usize section = 0; section < preload.materials.Size(); ++section) {
            materials.Value()[section] = PreloadMaterialId(preload.materials[section]);
        }

        built = preload.meshPrepare.Build(allocator_, preload.prepareRow, preload.meshId,
                                          materials.Value(), entries.Value()[index]);
        ++index;
    });
    if (!built) {
        return built;
    }

    out.meshPrepares = entries.Value();
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitMeshSwaps(bool accepted) noexcept {
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        Primitive& primitive = primitives_[index];
        if (accepted && primitive.swapInFlight) {
            CompleteMeshSwap(index);
        }

        primitive.meshPrepare.Commit(accepted);
        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
    }

    lodPreloads_.ForEach([accepted](const ObjectHandle&, SkinnedLodPreload& preload) noexcept {
        preload.meshPrepare.Commit(accepted);
    });
}

void RenderSceneSubsystem::CompleteMeshSwap(uint32 index) noexcept {
    Primitive& primitive = primitives_[index];
    Primitive& former = primitives_[primitive.predecessor];
    // 붙잡던 요청은 필요 없다. view가 없어져 준비를 기다리지 않고 바꾼 것도 거둔다.
    primitive.meshPrepare.Cancel();
    primitive.state = PrimitiveState::Live;
    primitive.instance = former.instance;
    instancePrimitives_[primitive.instance.slot.index] = index;
    primitive.addSent = true;
    primitive.predecessor = NoPrimitive;
    primitive.canRestorePredecessor = false;
    primitive.meshBuild = changesBuilt_;

    // 행에 있는 것은 옛 프리미티브가 보낸 것이다. 아직 보내지 못한 변경도 이어받는다. LOD 목록은
    // CommitInstanceLods가 이어받았다.
    primitive.transformDirty = former.transformDirty;
    primitive.velocityReset = former.velocityReset;
    primitive.splineDirty = former.splineDirty;
    primitive.customDataDirty = former.customDataDirty;
    primitive.indirectMeshSent = former.indirectMeshSent;
    primitive.indirectSectionsSent = former.indirectSectionsSent;
    former.indirectMeshSent = InstanceLodLists::None;
    primitive.selectionSent = primitive.selectionInFlight;
    primitive.casterFlagsSent = primitive.casterFlagsInFlight;
    primitive.sectionRevisionSent = primitive.sectionRevisionInFlight;
    primitive.visibilityRevisionSent = primitive.visibilityRevisionInFlight;

    // 페이지의 텍스처 기록도 이어 쓴다. 새로 만들면 텍스처가 선명해진 것으로 보여 페이지를 다시
    // 그린다. 쓰는 텍스처는 다음 Prepare가 새 메시로 고쳐 적는다.
    const bool pagesMoved = primitive.pageTextures.moved;
    primitive.pageTextures = former.pageTextures;
    primitive.pageTextures.moved = primitive.pageTextures.moved || pagesMoved;
    primitive.pageTextures.usesDirty = true;
    primitive.pageLods = former.pageLods;
    primitive.pageLodsSent = former.pageLodsSent;
    primitive.drawsPages = former.drawsPages;
    former.pageTextures = TextureUserRecord{};

    // 옛 메시와 머티리얼은 다음 Prepare가 놓는다. id는 더 갖지 않는다.
    former.instance = render::RenderInstanceId{};
    former.addSent = false;
    former.state = PrimitiveState::Replaced;
}

} // namespace rocks
