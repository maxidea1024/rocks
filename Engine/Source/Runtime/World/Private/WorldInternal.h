#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistryOptions.h>
#include <World/ActorRegeneration.h>

// World 구현 파일들이 함께 쓰는 내부 helper다(공개 API 아님). 시험은
// <World/Private/WorldInternal.h>로 판정 함수를 직접 본다.
namespace rocks {
struct ActorAdoptGroup;
struct ActorAdoptLink;
struct ComponentAnchorFrame;
struct PrefabAdoption;
} // namespace rocks

namespace rocks::detail {

// 진행 중인 증분 cycle을 끝까지 진행하는 Step 상한과 그 Step의 예산이다(종료 — GC 설계 17.3절).
// 예산 없는 Step 하나가 단계 하나를 끝내므로 몇 번이면 Idle이다.
inline constexpr uint32 FullCollectionFinishSteps = 64;
inline constexpr GcBudget UnboundedFinishBudget{GcBudget::DefaultMaxObjects, 0};

// Level 배열에서 Actor를 떼지 못했을 때의 Fatal 메시지다. 떼기는 World 정리 안에서만 하므로 실패는
// 일어날 수 없다 — 공개 API로 닿는 하나는 Level을 PinForEncode로 고정한 채 Tick해 그 프레임의
// Actor 정리가 고정된 배열을 고치려는 경우다(Busy). 그때는 계약(고정도 Tick 전에 반환)을 밝힌다.
inline const char* LevelDetachFailureMessage(ErrorCode error) noexcept {
    if (error == ErrorCode::Busy) {
        return "A Level was pinned for encoding across World::Tick; return PinForEncode pins "
               "before Tick or Shutdown (World ownership contract)";
    }

    return "World could not detach an actor from its Level";
}

// Actor 묶음 편입의 Component 하나다(World::CollectActorBatch가 채운다).
struct BatchComponent {
    ObjectHandle handle;
    ObjectHandle actor;
    bool scene = false;
    bool staticMobility = false;
    // 저장된 부착 부모다(검증 뒤 — 끊으면 null).
    ObjectHandle parent;
    // 부모가 묶음 밖 이 World의 SceneComponent다(복원 — 끊지 않고 잇는다).
    bool externalParent = false;
    // 부모가 구간의 attachParent다(Actor 묶음 편입 — attachParent 필드도 쓴다, 12.6절).
    bool groupParent = false;
};

// 구운 최상위 root 하나다(Actor 묶음 편입 — components 번호와 새 상대 Transform, 12.6절).
struct BakedRoot {
    usize component = 0;
    Transform relative;
    // 앵커 모드의 앵커 frame이다(ActorAdoptOptions::rootFrames 항목 — 항등이면 null).
    const ComponentAnchorFrame* frame = nullptr;
};

// Actor 묶음 편입의 Actor 하나다. components의 [firstComponent, firstComponent + componentCount)가
// 이 Actor 것이다(검증이 Actor마다 연속으로 넣는다).
struct BatchActor {
    ObjectHandle handle;
    usize firstComponent = 0;
    usize componentCount = 0;
    // components 배열에 null이 있었다(순서를 지키며 뺀다).
    bool hasNull = false;
    // rootComponent가 components 밖이다(비운다).
    bool clearRoot = false;
    // 저장된 영속 Entity ID와 World 안 Entity ID다(Docs/Design/WorldEditing.ko.md 2.3절).
    Guid entityGuid;
    Guid entityId;
    // Actor의 rootComponent다(components 안이 아니면 정리가 비운다).
    ObjectHandle root;
    // 레벨 스크립트다(Actor::IsLevelScript — 레벨 편입만 받고 수명은 마지막, LevelScript 11.5절).
    bool levelScript = false;
};

// 기존 Level에 Actor 묶음을 넣는 편입이다(Docs/Design/LevelPackage/06-World.ko.md 6.7절 LP-W12 —
// 레벨 편입·구조 복원 공용, Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절). 단계:
// CollectActorBatch(검증·용량 — 바꾸지 않음) → RecordActorBatch(장부·타입 규칙 — 실패하면
// 되돌림) → FinishActorBatch(정리·부착·수명 — 실패하지 않음).
struct ActorBatch {
    explicit ActorBatch(Allocator& allocator) noexcept
        : baked(allocator), anchored(allocator), settling(allocator), actors(allocator),
          components(allocator), actorSlots(allocator), componentIndex(allocator),
          createdSlots(allocator) {
    }

    ObjectHandle level;
    // 레벨 인스턴스 Guid다(Entity ID 결합 — 빈 값이면 entityGuid 그대로).
    Guid instanceGuid;
    // Level이 클러스터 루트다(완전한 배치 Actor 레코드를 소속으로 적는다).
    bool clustered = false;
    // 구조 복원이다: 묶음 밖 부모가 이 World의 SceneComponent면 끊지 않고 잇는다.
    bool restore = false;
    // Actor 묶음 편입(AdoptActors — Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.2절)이다: Level의
    // spawnedActors_에 넣는다(spawned), Entity ID는 entityIds(비면 entityGuid·instanceGuid 결합),
    // 구간(groups)마다 구움·바깥 부착·원자 hook, 클러스터 소속은 실제 소속 질의로 적는다.
    bool spawned = false;
    bool inspectMembership = false;
    // 레벨이 준 Actor들이다(레벨 본문이나 배치 prefab — ActorRecord::fromLevel).
    bool fromLevel = false;
    // 레벨 본문이다(AdoptLevel). 명단을 적을지를 이 묶음에서 정한다(World::KeepsNetRoster).
    bool levelBody = false;
    // 복제로 받은 Actor들이다(ActorAdoptOptions::received).
    bool received = false;
    // Entity ID가 이번 spawn에 새로 낸 난수에서 왔다(ActorAdoptOptions::freshIds).
    bool freshIds = false;
    // prefab으로 만든 인스턴스면 그 출처와 배치 번호다(ActorAdoptOptions::prefabParts).
    const PrefabAdoption* prefab = nullptr;
    // 묶음의 객체가 담은 연결이다(ActorAdoptOptions::entityLinks).
    Span<const ActorAdoptLink> links;
    Span<const Guid> entityIds;
    // ActorAdoptOptions::standsFor다.
    Span<const Guid> standsFor;
    Span<const ActorAdoptGroup> groups;
    // Actor마다 앵커 frame이다(ActorAdoptOptions::rootFrames — 비면 모두 항등).
    Span<const ComponentAnchorFrame> rootFrames;
    // 구간의 구운 최상위 root다(CollectActorBatch가 계산하고 편입이 쓴다).
    Array<BakedRoot> baked;
    // 앵커를 둘 최상위 root다(relative 칸이 앵커 값 — ActorAdoptTransform::Anchor).
    Array<BakedRoot> anchored;
    // 구움 합성이 Transform으로 나타나지 않아 수집이 실패했다(ActorAdoptFailure 세부 원인).
    bool bakeNotRepresentable = false;
    // 구간마다 막힌 자리를 볼 Actor의 번호다(NothingToSettle이면 보지 않는다). 볼 구간이 없으면
    // 비었다.
    static constexpr uint32 NothingToSettle = NumericLimits<uint32>::Max();
    Array<uint32> settling;
    // 자리가 막혀 구간 하나가 실패했다(ActorAdoptFailure 세부 원인).
    bool spawnBlocked = false;
    // 첫 Actor의 Level 배열 위치다(다음 Actor는 하나씩 뒤).
    uint32 firstPosition = 0;
    // 끊거나 비운 항목 수다(LevelAdoption::droppedEntries).
    uint32 droppedEntries = 0;
    // 그 가운데 null이 아닌데 끊은 연결 수다(LevelAdoption::brokenLinks).
    uint32 brokenLinks = 0;
    // 모르는 타입이라 빈 원소가 된 Actor와 component의 수다(LevelRosterState::skippedObjects).
    uint32 skippedObjects = 0;
    // components에 LightComponent가 있다(World::LightRevision을 올린다).
    bool hasLight = false;
    Array<BatchActor> actors;
    Array<BatchComponent> components;
    // slot → actors·components 색인이다(중복·부착 부모 조회).
    HashMap<uint32, uint32> actorSlots;
    HashMap<uint32, uint32> componentIndex;
    // 명단에 넣었는지와, 이 묶음의 것이 시작하는 자리다(World::RecordPlacedNetActors).
    bool inRoster = false;
    usize firstRosterActor = 0;
    usize firstRosterPart = 0;
    usize firstDormantActor = 0;
    usize firstDormantPart = 0;
    // RecordActorBatch가 만든 Actor 레코드 자리다(되돌리기).
    Array<SlotHandle> createdSlots;
};

#if ROCKS_WITH_EDITOR_DATA
// object 하나의 옮길 엔진 필드(기본값과 다른 것)를 분리한다 — 재생성과 같은 규칙(ScriptRuntime
// 32.52절 c5b-D3). WorldSettings 클래스 교체 수리도 쓴다(Docs/Design/WorldSettings 2.5절 4).
// 분리할 수 없는 필드는 unrecorded로 센다.
Result<void> CaptureCarriedFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, Array<ActorRegenerationFields>& out,
                                  uint32& unrecorded, StringView world) noexcept;

// 분리한 필드를 remap한 새 객체의 같은 FieldId·같은 모양 필드에 쓴다(c5b-D2). 맞는 필드가 없으면
// dropped, 쓰기 실패는 lost로 센다(Error 로그).
void AssignCarriedFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Array<ActorRegenerationFields>& fields, ActorRegenerationRemap remap,
                         void* user, ActorRegenerationFieldOutcome& outcome,
                         StringView world) noexcept;
#endif

} // namespace rocks::detail
