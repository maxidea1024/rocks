#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// LOD만 바뀐 메시를 장면의 행을 둔 채 바꾼다(Docs/Design/EngineRuntime 30.9.7절). 새 프리미티브는
// packet이 받아들여질 때까지 id를 갖지 않는다. 그동안 옛 프리미티브가 이동과 선택을 받는다.
namespace rocks {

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
            if (!AssignInstance(primitive)) {
                primitive.state = PrimitiveState::Pending;
            }

            continue;
        }

        if (!IsInLeavingLevel(primitive.component)) {
            primitive.lighting = FindLighting(primitive);
        }
    }
}

usize RenderSceneSubsystem::MarkMeshSwaps() noexcept {
    for (Primitive& primitive : primitives_) {
        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        if (primitive.state == PrimitiveState::Swapping && IsSendable(primitive)) {
            primitive.swapInFlight = true;
            primitives_[primitive.predecessor].swapOutInFlight = true;
            ++count;
        }
    }

    return count;
}

void RenderSceneSubsystem::CommitMeshSwaps(bool accepted) noexcept {
    for (uint32 index = 0; index < static_cast<uint32>(primitives_.Size()); ++index) {
        Primitive& primitive = primitives_[index];
        if (accepted && primitive.swapInFlight) {
            CompleteMeshSwap(index);
        }

        primitive.swapInFlight = false;
        primitive.swapOutInFlight = false;
    }
}

void RenderSceneSubsystem::CompleteMeshSwap(uint32 index) noexcept {
    Primitive& primitive = primitives_[index];
    Primitive& former = primitives_[primitive.predecessor];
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
