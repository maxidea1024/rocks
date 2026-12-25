#include <Core/Hash/Crc32.h>
#include <Core/Text/NameComponent.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedRenderSource.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>

// 인스턴스 정적 메시가 렌더러에 보낼 값이다(Docs/Design/EngineRuntime 43.12절 CM6a4a).
namespace rocks {

namespace {

// 해시가 0일 때의 seed다(UE InitializeInstancingRandomSeed와 같은 값).
constexpr int32 FallbackRandomSeed = 42;

uint32 HashGuid(const Guid& id) noexcept {
    uint8 bytes[16];
    for (uint32 at = 0; at < 8; ++at) {
        bytes[at] = static_cast<uint8>(id.high >> (at * 8));
        bytes[at + 8] = static_cast<uint8>(id.low >> (at * 8));
    }

    return Crc32(Span<const uint8>(bytes, sizeof(bytes)));
}

} // namespace

void InstancedStaticMeshComponent::SetInstancingRandomSeed(int32 seed) noexcept {
    if (instancingRandomSeed_ != seed) {
        instancingRandomSeed_ = seed;
        renderChanges_.NoteRandomSeed();
    }
}

void InstancedStaticMeshComponent::OnRandomSeedAssigned() noexcept {
    renderChanges_.NoteRandomSeed();
}

void InstancedStaticMeshComponent::SetInstanceMinDrawDistance(int32 distance) noexcept {
    if (instanceMinDrawDistance_ != distance) {
        instanceMinDrawDistance_ = distance;
        renderChanges_.NoteValues();
    }
}

void InstancedStaticMeshComponent::OnDrawDistanceAssigned() noexcept {
    renderChanges_.NoteValues();
}

int32 InstancedStaticMeshComponent::EffectiveRandomSeed() const noexcept {
    if (instancingRandomSeed_ != 0 || !HasWorld()) {
        return instancingRandomSeed_ != 0 ? instancingRandomSeed_ : FallbackRandomSeed;
    }

    World& world = GetWorld();
    uint32 hash = HashGuid(world.GetEntityId(GetOwner()));
    // 이름은 MaxNameComponentBytes를 넘지 않아 할당하지 않는다. 이름 없는 컴포넌트는 Actor의 값만
    // 쓴다.
    StringBuilder<MaxNameComponentBytes + 1> name(perInstanceSmData_.GetAllocator());
    if (world.Objects().GetName(world.Access(), Handle(), name)) {
        const StringView text = name.View();
        hash = Crc32(
            Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()), hash);
    }

    return hash == 0 ? FallbackRandomSeed : static_cast<int32>(hash);
}

void InstancedStaticMeshComponent::StartRenderChanges() noexcept {
    renderChanges_.Start(MatchedIds().SlotCount());
}

void InstancedStaticMeshComponent::StopRenderChanges() noexcept {
    renderChanges_.Stop();
}

Result<bool>
InstancedStaticMeshComponent::BuildRenderChanges(FrameArena& arena,
                                                 render::RenderInstanceGroupUpdate& out) noexcept {
    const InstanceIdTable& ids = MatchedIds();
    if (!renderChanges_.HasChanges()) {
        // 바뀌지 않은 컴포넌트에서 seed(이름과 id의 해시)를 구하지 않는다.
        out = render::RenderInstanceGroupUpdate{};
        return Result<bool>::Success(false);
    }

    InstancedRenderSource source{perInstanceSmData_.View(), perInstanceSmCustomData_.View(), ids,
                                 EffectiveRandomSeed(), render::RenderInstanceGroupValues{}};
    source.values.customDataCount = static_cast<uint32>(numCustomDataFloats_);
    source.values.fadeStartDistance = static_cast<float>(instanceStartCullDistance_);
    source.values.fadeEndDistance = static_cast<float>(instanceEndCullDistance_);
    source.values.minDrawDistance = static_cast<float>(instanceMinDrawDistance_);
    return renderChanges_.Build(arena, source, out);
}

void InstancedStaticMeshComponent::CommitRenderChanges(bool accepted) noexcept {
    renderChanges_.Commit(accepted);
}

Result<void> InstancedStaticMeshComponent::ReserveRenderChanges(usize total) noexcept {
    const usize count = perInstanceSmData_.Size();
    const usize added = total > count ? total - count : 0u;
    return renderChanges_.TryReserve(MatchedIds().SlotCount() + static_cast<uint32>(added));
}

void InstancedStaticMeshComponent::NoteCustomData(int32 first, int32 count) noexcept {
    const InstanceIdTable& ids = MatchedIds();
    for (int32 at = 0; at < count; ++at) {
        renderChanges_.NoteCustomData(ids.IdAt(first + at).slot);
    }
}

void InstancedStaticMeshComponent::SyncRenderState(
    Span<const InstanceIndexUpdate> updates) noexcept {
    // 옮기기만 한 알림은 수를 바꾸지 않는다. 여기서 거르지 않으면 상태 만들기가 실패한 컴포넌트가
    // 움직일 때마다 다시 만들려 한다.
    bool mayChangeCount = false;
    for (const InstanceIndexUpdate& update : updates) {
        mayChangeCount = mayChangeCount || update.type == InstanceIndexUpdateType::Added ||
                         update.type == InstanceIndexUpdateType::Removed ||
                         update.type == InstanceIndexUpdateType::Cleared ||
                         update.type == InstanceIndexUpdateType::Reset;
    }

    if (!mayChangeCount) {
        return;
    }

    // 인스턴스 수가 0과 아닌 값 사이를 오갈 때만 다르다. 등록 전·해제 뒤에는 무동작이고 실패는
    // RecreateSystemStateNow가 알린다.
    if (HasSystemState(SystemStateKind::Render) != WantsSystemState(SystemStateKind::Render)) {
        (void)RecreateSystemStateNow(SystemStateKind::Render);
    }
}

void InstancedStaticMeshComponent::SyncRenderChanges(
    Span<const InstanceIndexUpdate> updates) noexcept {
    for (const InstanceIndexUpdate& update : updates) {
        switch (update.type) {
        case InstanceIndexUpdateType::Added:
            renderChanges_.NoteAdded(update.instanceId.slot, update.index);
            break;
        case InstanceIndexUpdateType::Removed:
            renderChanges_.NoteRemoved(update.instanceId.slot, supportRemoveAtSwap_
                                                                   ? InstancedRenderChanges::NoIndex
                                                                   : update.index);
            break;
        case InstanceIndexUpdateType::Relocated:
            // 당긴 인스턴스는 Removed의 번호부터 끝까지로 적었다.
            if (supportRemoveAtSwap_) {
                renderChanges_.NoteRenumbered(update.instanceId.slot);
            }

            break;
        case InstanceIndexUpdateType::TransformChanged:
            renderChanges_.NoteTransform(update.instanceId.slot,
                                         update.teleport != TeleportMode::None);
            break;
        case InstanceIndexUpdateType::Cleared:
            renderChanges_.NoteRebuilt(0);
            break;
        case InstanceIndexUpdateType::Reset:
            // NotifyRebuilt가 적었다.
        case InstanceIndexUpdateType::AllTransformsChanged:
            // 컴포넌트의 이동은 장면 인스턴스의 변환으로 간다.
        case InstanceIndexUpdateType::Destroyed:
            break;
        }
    }
}

} // namespace rocks
