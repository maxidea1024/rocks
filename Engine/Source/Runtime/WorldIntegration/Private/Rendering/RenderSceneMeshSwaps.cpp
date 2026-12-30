#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// LOD만 바뀐 메시를 장면의 행을 둔 채 바꾼다(Docs/Design/EngineRuntime 30.9.7절). 새 프리미티브는
// packet이 받아들여질 때까지 id를 갖지 않는다. 그동안 옛 프리미티브가 이동과 선택을 받는다.
namespace rocks {

namespace {

// 끝난 준비를 이만큼 쥐고 있으면 다시 요청한다. 렌더러가 놓기 전이어야 한다.
constexpr uint32 PrepareRenewFrames = static_cast<uint32>(render::RenderMeshPrepareKeepFrames / 4);
// 경로 추적 view가 있을 때 끝난 교체를 모으며 쥐는 Prepare 수의 상한이다.
constexpr uint32 MaxHeldFrames = 120;

} // namespace

bool RenderSceneSubsystem::CanSwapMesh(const Primitive& primitive) const noexcept {
    if (!primitive.canRestorePredecessor || primitive.predecessor == NoPrimitive ||
        primitive.kind == render::RenderInstanceKind::SkinnedMesh) {
        return false;
    }

    const Primitive& drawn = primitives_[primitive.predecessor];
    return drawn.addSent && !drawn.sceneMesh && !primitive.sceneMesh &&
           drawn.mesh.asset == primitive.mesh.asset && drawn.mesh.version == primitive.mesh.version;
}

void RenderSceneSubsystem::StartMeshSwap(Primitive& primitive) noexcept {
    primitive.state = PrimitiveState::Swapping;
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
            CancelMeshPrepare(primitive);
            if (!AssignInstance(primitive)) {
                primitive.state = PrimitiveState::Pending;
            }

            continue;
        }

        if (!IsInLeavingLevel(primitive.component)) {
            primitive.lighting = FindLighting(primitive);
        }

        // 한 번 끝나면 다시 기다리지 않는다. 그 뒤의 요청은 준비한 것을 붙잡을 뿐이다.
        primitive.meshPrepared = primitive.meshPrepared ||
                                 (primitive.meshPrepare && primitive.meshPrepare->State() !=
                                                               render::RenderRequestState::Waiting);
        primitive.preparedFrames += primitive.meshPrepared ? 1u : 0u;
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
        if (primitive.state == PrimitiveState::Swapping) {
            isWaiting = isWaiting || !primitive.meshPrepared;
            oldest = math::Max(oldest, primitive.preparedFrames);
        }
    }

    return isWaiting && oldest <= MaxHeldFrames;
}

usize RenderSceneSubsystem::MarkMeshSwaps() noexcept {
    for (Primitive& primitive : primitives_) {
        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
        primitive.meshPrepareInFlight = false;
    }

    // view가 없으면 렌더러가 준비를 판정하지 않는다. 끊길 그림도 없으므로 바로 바꾼다.
    const bool prepares = !lodViews_.IsEmpty();
    const bool holds = HoldsMeshSwaps();
    usize count = 0;
    for (Primitive& primitive : primitives_) {
        // 렌더러가 모르는 메시나 머티리얼을 가리키면 요청은 실패하고 교체는 행을 뺀다.
        if (primitive.state != PrimitiveState::Swapping || !IsSendable(primitive)) {
            continue;
        }

        if (!prepares || (primitive.meshPrepared && !holds)) {
            primitive.swapInFlight = true;
            primitives_[primitive.predecessor].swapOutInFlight = true;
            ++count;
            continue;
        }

        primitive.meshPrepareInFlight =
            primitive.meshPrepared
                ? primitive.preparedFrames - primitive.renewedFrames >= PrepareRenewFrames
                : !primitive.meshPrepare;
    }

    return count;
}

Result<void> RenderSceneSubsystem::BuildMeshPrepares(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    usize count = 0;
    for (const Primitive& primitive : primitives_) {
        count += primitive.meshPrepareInFlight ? 1u : 0u;
    }

    auto entries = arena.TryNewArray<render::RenderInstanceMeshPrepare>(count);
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    usize index = 0;
    for (Primitive& primitive : primitives_) {
        if (!primitive.meshPrepareInFlight) {
            continue;
        }

        auto materials = arena.TryNewArray<render::RenderMaterialId>(primitive.materialIds.Size());
        auto prepare = SharedPtr<render::RenderMeshPrepare>::TryMake(allocator_);
        if (!materials || !prepare) {
            return Result<void>::Failure(!materials ? materials.Error() : prepare.Error());
        }

        auto source =
            SharedPtr<render::RenderMeshPrepareSource>::TryMake(allocator_, prepare.Value());
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        for (usize section = 0; section < primitive.materialIds.Size(); ++section) {
            materials.Value()[section] = primitive.materialIds[section];
        }

        render::RenderInstanceMeshPrepare& entry = entries.Value()[index++];
        entry.id = primitives_[primitive.predecessor].instance;
        entry.mesh = primitive.meshId;
        entry.sectionMaterials = materials.Value();
        entry.source = Move(source.Value());
        // 준비한 것을 붙잡던 앞 요청은 새 요청이 대신한다.
        if (primitive.meshPrepare) {
            primitive.meshPrepare->Cancel();
        }

        primitive.meshPrepare = Move(prepare.Value());
    }

    out.meshPrepares = entries.Value();
    return Result<void>::Success();
}

void RenderSceneSubsystem::CancelMeshPrepare(Primitive& primitive) noexcept {
    if (primitive.meshPrepare) {
        primitive.meshPrepare->Cancel();
        primitive.meshPrepare.Reset();
    }

    primitive.meshPrepareInFlight = false;
    primitive.meshPrepared = false;
    primitive.preparedFrames = 0;
    primitive.renewedFrames = 0;
}

void RenderSceneSubsystem::CommitMeshSwaps(bool accepted) noexcept {
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        Primitive& primitive = primitives_[index];
        if (accepted && primitive.swapInFlight) {
            CompleteMeshSwap(index);
        }

        if (primitive.meshPrepareInFlight) {
            if (accepted) {
                primitive.renewedFrames = primitive.preparedFrames;
            } else {
                // 렌더러가 받지 못한 요청이다. 다음 packet에 새로 싣는다. packet을 만들다
                // 실패했으면 렌더러가 아직 쥐고 있는 앞 요청일 수 있으므로 거두고 놓는다.
                if (primitive.meshPrepare) {
                    primitive.meshPrepare->Cancel();
                    primitive.meshPrepare.Reset();
                }
            }
        }

        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
        primitive.meshPrepareInFlight = false;
    }
}

void RenderSceneSubsystem::CompleteMeshSwap(uint32 index) noexcept {
    Primitive& primitive = primitives_[index];
    Primitive& former = primitives_[primitive.predecessor];
    // 붙잡던 요청은 필요 없다. view가 없어져 준비를 기다리지 않고 바꾼 것도 거둔다.
    CancelMeshPrepare(primitive);
    primitive.state = PrimitiveState::Live;
    primitive.instance = former.instance;
    instancePrimitives_[primitive.instance.slot.index] = index;
    primitive.addSent = true;
    primitive.predecessor = NoPrimitive;
    primitive.canRestorePredecessor = false;
    primitive.meshBuild = changesBuilt_;

    // 행에 있는 것은 옛 프리미티브가 보낸 것이다. 아직 보내지 못한 변경도 이어받는다.
    primitive.transformDirty = former.transformDirty;
    primitive.velocityReset = former.velocityReset;
    primitive.splineDirty = former.splineDirty;
    primitive.virtualTextureLodsSent = former.virtualTextureLodsSent;
    former.virtualTextureLodsSent = VirtualTextureLodLists::None;
    primitive.indirectMeshSent = former.indirectMeshSent;
    primitive.indirectSectionsSent = former.indirectSectionsSent;
    former.indirectMeshSent = VirtualTextureLodLists::None;
    primitive.selectionSent = primitive.selectionInFlight;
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
