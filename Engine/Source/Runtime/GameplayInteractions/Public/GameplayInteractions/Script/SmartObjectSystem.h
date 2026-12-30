#pragma once

#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiController.h>
#include <GameplayInteractions/Ai/SmartObjectMoveTarget.h>
#include <GameplayInteractions/Script/SmartObjectEntrance.h>
#include <GameplayInteractions/Script/SmartObjectSearch.h>
#include <GameplayInteractions/Script/SmartObjectUse.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <ScriptWorld/ScriptWorldSystem.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <SmartObjects/SmartObjectEntranceSelection.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectLocationType.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectSlotState.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

class SmartObjectSubsystem;

// Sparks가 Smart Object를 찾고 쓰는 World 객체다(UE USmartObjectBlueprintFunctionLibrary —
// Docs/Design/SmartObject 7.2절). C++는 SmartObjectSubsystem을 바로 쓴다.
//
// 없는 자리나 이미 풀린 예약은 보통 일이라 빈 값이나 거짓이고 로그가 없다. 잘못된 인자와 할당
// 실패는 같은 결과에 Warning을 더한다. user 인자가 Controller면 그 Pawn이 사용자다. actor 인자는 준
// Actor 그대로다.
//
// Smart Object의 조건 안에서는 찾기와 읽기만 할 수 있다.
//
// 사용 예(Sparks):
//   let objects = World.System<SmartObjectSystem>();
//   let claim = objects.ClaimNearest(search, Location, vec3(2000, 2000, 500), this) ?? return;
//   let use = objects.Use(this, claim) ?? return;
//   await use.Finished;
ROCKS_CLASS(ScriptType)
class ROCKS_GAMEPLAYINTERACTIONS_API SmartObjectSystem final : public ScriptWorldSystem {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectSystem(Allocator& allocator) noexcept;
    ~SmartObjectSystem() noexcept;

    // --- 찾기 ---

    // center ± extent(cm) 상자 안 객체의 맞는 자리다. 순서는 등록 순서, 그다음 자리 번호다.
    ROCKS_FUNCTION(ScriptCallable)
    Array<SmartObjectSlotHandle> Find(const SmartObjectSearch& search, Vec3d center, Vec3d extent,
                                      WeakObjectRef<Actor> user) const noexcept;
    // actor의 SmartObjectComponent만 본다.
    ROCKS_FUNCTION(ScriptCallable)
    Array<SmartObjectSlotHandle> FindInActor(const SmartObjectSearch& search,
                                             WeakObjectRef<Actor> actor,
                                             WeakObjectRef<Actor> user) const noexcept;
    // Sparks는 struct를 ==로 비교하지 못한다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameObject(const SmartObjectHandle& a, const SmartObjectHandle& b) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSameSlot(const SmartObjectSlotHandle& a, const SmartObjectSlotHandle& b) const noexcept;
    // 등록된 객체와 그 자리인지다. 빈 handle은 거짓이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsObjectValid(const SmartObjectHandle& object) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSlotValid(const SmartObjectSlotHandle& slot) const noexcept;
    // object의 모든 자리다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Array<SmartObjectSlotHandle> Slots(const SmartObjectHandle& object) const noexcept;

    // --- 예약 ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool CanClaim(const SmartObjectSlotHandle& slot,
                  SmartObjectClaimPriority priority) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Optional<SmartObjectClaimHandle> Claim(const SmartObjectSlotHandle& slot,
                                           WeakObjectRef<Actor> user,
                                           SmartObjectClaimPriority priority) const noexcept;
    // 찾은 자리를 center에서 가까운 순으로 예약해 보고 처음 된 것을 준다.
    ROCKS_FUNCTION(ScriptCallable)
    Optional<SmartObjectClaimHandle> ClaimNearest(const SmartObjectSearch& search, Vec3d center,
                                                  Vec3d extent,
                                                  WeakObjectRef<Actor> user) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsClaimValid(const SmartObjectClaimHandle& claim) const noexcept;
    // 예약한 자리를 behavior로 쓰기 시작한다. 그 행동은 돌리지 않는다. 돌리려면 Use를 쓴다.
    ROCKS_FUNCTION(ScriptCallable)
    bool Occupy(const SmartObjectClaimHandle& claim,
                ClassRef<SmartObjectBehaviorDefinition> behavior) const noexcept;
    // 예약이나 점유를 푼다.
    ROCKS_FUNCTION(ScriptCallable) bool Release(const SmartObjectClaimHandle& claim) const noexcept;

    // --- 상태 ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<SmartObjectSlotState> SlotState(const SmartObjectSlotHandle& slot) const noexcept;
    // 월드에서 본 자리의 위치와 방향이다.
    ROCKS_FUNCTION(ScriptCallable, Pure)
    Optional<Transform> SlotTransform(const SmartObjectSlotHandle& slot) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    WeakObjectRef<Actor> OwnerActor(const SmartObjectHandle& object) const noexcept;

    ROCKS_FUNCTION(ScriptCallable)
    bool SetObjectEnabled(const SmartObjectHandle& object, bool enabled) const noexcept;
    // 까닭마다 따로 끈다. 하나라도 꺼져 있으면 객체는 꺼진다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SetObjectEnabledForReason(const SmartObjectHandle& object, const tags::Tag& reason,
                                   bool enabled) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsObjectEnabled(const SmartObjectHandle& object) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SetSlotEnabled(const SmartObjectSlotHandle& slot, bool enabled) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool IsSlotEnabled(const SmartObjectSlotHandle& slot) const noexcept;
    // actor의 모든 객체를 켜거나 끄고, 바꾼 객체 수를 준다.
    ROCKS_FUNCTION(ScriptCallable)
    int32 SetActorEnabled(WeakObjectRef<Actor> actor, bool enabled) const noexcept;

    // --- 태그와 event ---

    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasTag(const SmartObjectHandle& object, const tags::Tag& tag) const noexcept;
    // 더하거나 빼서 바뀌었으면 참이다.
    ROCKS_FUNCTION(ScriptCallable)
    bool AddTag(const SmartObjectHandle& object, const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool RemoveTag(const SmartObjectHandle& object, const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure)
    bool HasSlotTag(const SmartObjectSlotHandle& slot, const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool AddSlotTag(const SmartObjectSlotHandle& slot, const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool RemoveSlotTag(const SmartObjectSlotHandle& slot, const tags::Tag& tag) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    bool SendSlotEvent(const SmartObjectSlotHandle& slot, const tags::Tag& tag) const noexcept;

    // --- 입구 ---

    // user가 쓸 수 있는 입구다. from은 가까운 입구를 고르는 기준 위치다. 확인은 모두 한다.
    ROCKS_FUNCTION(ScriptCallable)
    Optional<SmartObjectEntrance> FindEntrance(const SmartObjectSlotHandle& slot,
                                               WeakObjectRef<Actor> user,
                                               SmartObjectLocationType locationType,
                                               SmartObjectEntranceSelection selection,
                                               Vec3d from) const noexcept;

    // --- blackboard ---

    // SmartObjectClaimHandle을 담는 Struct key에 쓴다.
    ROCKS_FUNCTION(ScriptCallable)
    bool SetBlackboardClaim(WeakObjectRef<BlackboardComponent> blackboard, StringView key,
                            const SmartObjectClaimHandle& claim) const noexcept;
    ROCKS_FUNCTION(ScriptCallable)
    Optional<SmartObjectClaimHandle> BlackboardClaim(WeakObjectRef<BlackboardComponent> blackboard,
                                                     StringView key) const noexcept;

    // --- 쓰기 ---

    // 입구까지 걸어가서 자리의 StateTree를 돌린다. 시작하지 못하면 예약을 풀고 null이다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<SmartObjectUse> Use(WeakObjectRef<AiController> controller,
                                      const SmartObjectClaimHandle& claim) const noexcept;
    // 걷지 않고 지금 있는 곳에서 돌린다.
    ROCKS_FUNCTION(ScriptCallable)
    WeakObjectRef<SmartObjectUse> UseAt(WeakObjectRef<AiController> controller,
                                        const SmartObjectClaimHandle& claim) const noexcept;

protected:
    void OnReleased() noexcept override;
    void OnFrame() const noexcept override;

private:
    // 이 World의 저장소다. World가 끝났거나 저장소가 없으면 Warning을 한 번 남기고 null이다.
    SmartObjectSubsystem* Objects() const noexcept;
    // function이 error로 실패했다. 보통 일이면 로그가 없다. 늘 거짓이다.
    bool Fail(StringView function, ErrorCode error) const noexcept;
    template <class T>
    bool Check(StringView function, const Result<T>& result) const noexcept {
        return result.IsOk() || Fail(function, result.Error());
    }

    // find(objects, filter, user, out)로 찾은 자리다.
    template <class Search>
    Array<SmartObjectSlotHandle> FindWith(StringView function, const SmartObjectSearch& search,
                                          ObjectHandle user, Search&& find) const noexcept;
    WeakObjectRef<SmartObjectUse> StartUse(StringView function, ObjectHandle controller,
                                           const SmartObjectClaimHandle& claim,
                                           SmartObjectMoveTarget moveTo) const noexcept;

    // 시작한 쓰기를 끝날 때까지 붙잡는다. 스크립트가 부르는 함수는 const라 World로 자신을 고친다.
    Result<void> Hold(ObjectHandle use) const noexcept;
    // 끝난 쓰기를 알린다.
    void FinishUses(World& world) noexcept;

    ROCKS_NATIVE() Allocator* allocator_;
    // 끝나지 않은 쓰기다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "uses") ObjectRefArray<SmartObjectUse> uses_;
    // 끝을 알린 뒤 다음 프레임까지 붙잡는 쓰기다.
    ROCKS_PROPERTY(Transient, ReadOnly, Name = "ended") ObjectRefArray<SmartObjectUse> ended_;
    ROCKS_NATIVE() mutable bool warnedMissing_ = false;
};

} // namespace rocks
