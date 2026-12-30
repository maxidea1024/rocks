#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Meta/GeneratedType.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <SmartObjects/SmartObjectClaimHandle.h>
#include <SmartObjects/SmartObjectClaimPriority.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectEvent.h>
#include <SmartObjects/SmartObjectHandle.h>
#include <SmartObjects/SmartObjectOccupancy.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectSlotState.h>
#include <SmartObjects/SmartObjectTagWatch.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <Tags/Tag.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldConditionInvalidator.h>
#include <World/World.h>

namespace rocks {

class LineBatcher;
class SmartObjectCollectionComponent;
class SmartObjectComponent;
struct SmartObjectCollectionEntry;
struct SmartObjectRuntime;
struct SmartObjectSlotRuntime;
struct SmartObjectWorldState;

namespace detail {
class SmartObjectDrawSource;
} // namespace detail

// World 하나의 Smart Object를 모두 가진 곳이다(UE USmartObjectSubsystem — Docs/Design/SmartObject
// 4장). 자리를 찾고, 예약하고, 점유하고, 비운다. SmartObjectComponent가 자기 객체를 등록하고,
// 컴포넌트 없이 Create로 만들 수도 있다. Game·Tryout World에서 돌고, 편집 World에서는
// StartInEditor를 부를 때만 돈다.
//
// 쓰는 순서는 찾기 → ClaimSlot(가는 동안 남이 쓰지 못한다) → OccupySlot(도착) → ReleaseSlot이다.
//
// 사용 예:
//   auto* objects = world.GetSubsystem<SmartObjectSubsystem>();
//   auto slot = objects->FindSmartObject(box, filter, user);
//   if (slot && slot.Value().IsSet()) {
//       auto claim = objects->ClaimSlot(slot.Value(), SmartObjectClaimPriority::Normal,
//       Move(user));
//       ...                                          // 자리까지 이동한다
//       auto use = objects->OccupySlot(claim.Value(), TypeIdOf<SitBehavior>());
//       ...
//       (void)objects->ReleaseSlot(claim.Value());
//   }
//
// 되부르기: event와 무효화 알림 안에서는 모든 함수를 부를 수 있다. Read 함수의 fn, 찾기의
// predicate, 선택 조건 안에서 고치는 함수를 부르면 Error 뒤 Busy다. 돌려준 handle은 언제든 옛것이
// 될 수 있으며, 옛 handle로 부르면 StaleHandle이다.
//
// 시작 전(OnWorldBeginPlay 앞, 돌리지 않는 편집 World)과 CVar smart_object.enabled를 끈 World에서
// Create·예약은 NotReady이고 찾기는 빈 결과다. World가 끝나는 동안은 ShuttingDown이다.
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_SMARTOBJECTS_API SmartObjectSubsystem final : public WorldSubsystem {
public:
    using EventDelegate = Delegate<void(const SmartObjectEvent&)>;
    // 예약이 밖에서 끊겼다. 부르는 동안 예약은 아직 유효하고, state는 끊기기 전의 상태다.
    using InvalidatedDelegate = Delegate<void(const SmartObjectClaimHandle&, SmartObjectSlotState)>;

    // 까닭 태그 수의 상한이다(World마다 — SMOD8).
    static constexpr uint32 MaxEnabledReasons = 16;

    explicit SmartObjectSubsystem(Allocator& allocator) noexcept;
    ~SmartObjectSubsystem() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "SmartObjects").
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    void PostInitialize(World& world) noexcept override;
    void OnWorldBeginPlay(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;
    bool IsTickable() const noexcept override {
        return true;
    }

    bool TickInEditor() const noexcept override {
        return true;
    }

    // 밀린 이동을 색인에 반영하고 색인을 정리한다.
    void OnTick(World& world, const TickContext& context) noexcept override;

    // --- 편집 World에서 돌리기(8.5절) ---

    // 편집 World에서 시작한다. 모아 둔 모음과 컴포넌트를 등록한다. 레벨에 저장하는 값은 바뀌지
    // 않는다. 돌고 있으면 그대로 성공이다. 오류: WrongContext(편집 World가 아니다), NotReady(CVar가
    // 꺼졌다), ShuttingDown(멈추는 중), 고치기 금지 구간이면 Busy.
    //
    // 사용 예(찾기를 시험하는 편집 도구):
    //   if (auto started = objects.StartInEditor(); !started) { return started; }
    //   (void)objects.FindSmartObjects(box, filter, user, slots);
    //   (void)objects.StopInEditor();
    Result<void> StartInEditor() noexcept;
    // 객체를 모두 없애고, 남은 컴포넌트를 다음 시작 때 등록하게 다시 모은다. 돌지 않으면 아무 일도
    // 없다. 오류: WrongContext, 고치기 금지 구간이면 Busy.
    Result<void> StopInEditor() noexcept;
    // 객체를 만들고 예약할 수 있는 때인지다.
    bool IsRunning() const noexcept;
    // 객체가 생기거나 없어지거나 옮겨질 때마다 오르는 번호다. 앞에서 읽은 값과 다르면 다시 찾는다.
    // 밀린 이동은 이 subsystem의 Tick이 반영한다.
    uint64 LayoutSerial() const noexcept;

    // --- 등록(4.3절) ---

    // component의 정의로 객체를 만들고 묶는다. 시작 전이면 시작할 때 한다. 정의 에셋이 등록한 동안
    // 바뀌었으면 새로 로드한 뒤에 한다. 보통 컴포넌트가 스스로 부른다. 오류: AlreadyExists(이미
    // 등록), InvalidArgument(정의가 없거나 위치가 유한하지 않다), NotReady(CVar가 꺼졌거나
    // component가 World에 등록되지 않았다), ShuttingDown, CapacityExceeded(객체가 너무 많다), 할당
    // 실패.
    Result<void> Register(SmartObjectComponent& component) noexcept;

    // component의 객체를 없애고 묶음을 푼다. 모음의 객체는 없애지 않고 점유만 중단한다(7.4절).
    // 등록하지 않았으면 아무 일도 없다. 오류: 고치기 금지 구간이면 Busy.
    Result<void> Unregister(SmartObjectComponent& component) noexcept;

    // collection의 항목마다 객체를 만들거나, 이미 등록된 컴포넌트의 객체를 모음에 넣는다(7.4절).
    // 시작 전이면 시작할 때 컴포넌트보다 먼저 한다. 만들지 못한 항목은 Error 로그 뒤 건너뛴다.
    // 보통 SmartObjectCollectionComponent가 스스로 부른다. 오류: AlreadyExists, NotReady(CVar가
    // 꺼졌거나 collection이 World에 등록되지 않았다), ShuttingDown, 레벨을 읽지 못함, 할당 실패.
    Result<void> Register(SmartObjectCollectionComponent& collection) noexcept;

    // collection이 남기던 객체를 놓는다. 컴포넌트가 없는 것은 없애고, 있는 것은 보통 객체가
    // 된다. 등록하지 않았으면 아무 일도 없다. 오류: 고치기 금지 구간이면 Busy.
    Result<void> Unregister(SmartObjectCollectionComponent& collection) noexcept;

    // 컴포넌트 없는 객체를 만든다. definition은 이 World의 Dictionary()로 만든 사본이어야 한다.
    // ownerData는 만든 쪽의 값이다(비어도 된다). 오류는 Register와 같다.
    Result<SmartObjectHandle> Create(SharedPtr<const SmartObjectTemplate> definition,
                                     const Transform& transform,
                                     InstancedStruct<> ownerData = {}) noexcept;

    // object를 모음이 남기는지다. 옛 handle이면 거짓이다.
    bool IsInCollection(SmartObjectHandle object) const noexcept;

    // 객체를 없앤다. 예약과 점유를 모두 중단한다. 없애는 중이면 그대로 성공이다. 오류: StaleHandle.
    Result<void> Destroy(SmartObjectHandle object) noexcept;

    // 객체를 옮긴다. 오류: StaleHandle, InvalidArgument(유한하지 않다), 할당 실패(그대로).
    Result<void> SetTransform(SmartObjectHandle object, const Transform& transform) noexcept;

    // component가 움직였다. 다음 찾기나 위치 읽기, 늦어도 이 subsystem의 Tick에 반영한다.
    void MarkMoved(const SmartObjectComponent& component) noexcept;

    // 묶이기 전에 파괴되는 component를 기다리던 모음의 객체를 없앤다(7.4절). 없으면 아무
    // 일도 없다. 컴포넌트가 스스로 부른다. 오류: 고치기 금지 구간이면 Busy, 고정 id를 만들지 못함.
    Result<void> DestroyUnbound(const SmartObjectComponent& component) noexcept;

    // 이 subsystem의 World다. Initialize 전과 Deinitialize 뒤에는 nullptr이다.
    World* GetWorld() const noexcept {
        return world_;
    }

    // 정의의 실행 사본을 만들 때 쓸 태그 사전이다. World에 사전이 없으면 빈 사전이다.
    const tags::TagDictionary& Dictionary() const noexcept;

    // predicate나 조건이나 읽는 함수가 지금 이 data를 쓰는지다. 그동안 고치는 함수는 모두 Error
    // 로그와 함께 Busy다.
    bool IsBeingRead() const noexcept {
        return readDepth_ != 0;
    }

    // --- 예약(4.4·4.5절) ---

    // slot을 예약한다. userData는 event로 보낸다(보통 SmartObjectActorUser). 선택 조건은 여기서
    // 보지 않는다. 찾기에 준 사용자 값으로 본다. 우선순위가 더 낮은 예약은 빼앗는다. 오류:
    // StaleHandle, NotReady(꺼짐), Busy(남이 쓴다). 예약을 알리는 동안 풀렸어도 StaleHandle이다.
    Result<SmartObjectClaimHandle> ClaimSlot(SmartObjectSlotHandle slot,
                                             SmartObjectClaimPriority priority,
                                             InstancedStruct<> userData = {}) noexcept;

    // 예약한 자리를 쓰기 시작한다. behaviorClass는 SmartObjectBehaviorDefinition 파생이다. 오류:
    // StaleHandle, NotReady(객체가 꺼졌거나, 모음의 객체인데 컴포넌트의 레벨이 없음), NotFound(그
    // 행동이 없다), InvalidArgument(이 예약의 자리가 아니거나 이미 점유했다).
    Result<SmartObjectOccupancy> OccupySlot(const SmartObjectClaimHandle& claim,
                                            TypeId behaviorClass) noexcept;

    // 예약이나 점유를 푼다. 무효화 알림은 부르지 않는다. 오류: StaleHandle, InvalidArgument(이미
    // 풀렸거나 다른 사용자의 것이다).
    Result<void> ReleaseSlot(const SmartObjectClaimHandle& claim) noexcept;

    // 예약이 밖에서 끊길 때(객체가 없어짐, 더 높은 우선순위가 빼앗음) 한 번 부를 것을 둔다. 앞의
    // 것을 바꾼다. 알림 안에서 ReleaseSlot을 불러도 된다. 오류는 ReleaseSlot과 같다.
    Result<void> SetSlotInvalidated(const SmartObjectClaimHandle& claim,
                                    InvalidatedDelegate invalidated) noexcept;
    Result<void> ClearSlotInvalidated(const SmartObjectClaimHandle& claim) noexcept;

    bool IsClaimValid(const SmartObjectClaimHandle& claim) const noexcept;
    // 지금 priority로 예약할 수 있는지다. 선택 조건은 보지 않는다.
    bool CanClaim(SmartObjectSlotHandle slot, SmartObjectClaimPriority priority) const noexcept;

    // --- 켜고 끄기(4.6절) ---

    // 게임 규칙의 까닭(SmartObjectGameplayReason)으로 켜거나 끈다. 까닭이 하나라도 꺼져 있으면
    // 객체는 꺼진다. 이미 한 예약은 끊지 않는다. 오류: StaleHandle.
    Result<void> SetEnabled(SmartObjectHandle object, bool enabled) noexcept;
    // 까닭을 정해 켜거나 끈다. 오류: 위와, InvalidArgument(빈 태그), CapacityExceeded(까닭이
    // MaxEnabledReasons개를 넘는다).
    Result<void> SetEnabledForReason(SmartObjectHandle object, const tags::Tag& reason,
                                     bool enabled) noexcept;
    // 자리 하나를 켜거나 끄고, 그 자리의 이전 값을 준다. 객체가 꺼져 있어도 값은 바뀐다.
    Result<bool> SetSlotEnabled(SmartObjectSlotHandle slot, bool enabled) noexcept;
    // actor의 모든 SmartObjectComponent의 객체를 켜거나 끈다. 바꾼 객체 수를 준다. 오류: actor가 이
    // World의 Actor가 아님, 할당 실패, SetEnabledForReason의 오류.
    Result<uint32> SetActorSmartObjectsEnabled(ObjectHandle actor, bool enabled) noexcept;
    Result<uint32> SetActorSmartObjectsEnabledForReason(ObjectHandle actor, const tags::Tag& reason,
                                                        bool enabled) noexcept;

    bool IsEnabled(SmartObjectHandle object) const noexcept;
    bool IsEnabledForReason(SmartObjectHandle object, const tags::Tag& reason) const noexcept;
    // 객체와 자리가 모두 켜졌는지다.
    bool IsSlotEnabled(SmartObjectSlotHandle slot) const noexcept;

    // --- 찾기(4.7절) ---

    // 원점이 box 안(경계 제외)에 있는 객체의 맞는 자리를 모두 out에 넣는다. out을 먼저 비운다.
    // 순서는 등록 순서, 그다음 자리 번호다. user는 선택 조건에 쓴다(비어도 된다). 오류:
    // InvalidArgument(box가 유효하지 않다), 할당 실패(out은 빈다).
    Result<void> FindSmartObjects(const Box<double>& box, const SmartObjectRequestFilter& filter,
                                  const InstancedStruct<>& user,
                                  Array<SmartObjectSlotHandle>& out) noexcept;
    // 그 첫 결과다. 없으면 빈 값이다. 그 뒤의 자리는 선택 조건도 묻지 않는다.
    Result<SmartObjectSlotHandle> FindSmartObject(const Box<double>& box,
                                                  const SmartObjectRequestFilter& filter,
                                                  const InstancedStruct<>& user) noexcept;
    // actors의 SmartObjectComponent만 본다. World에 없는 Actor는 건너뛴다.
    Result<void> FindSmartObjectsInActors(Span<const ObjectHandle> actors,
                                          const SmartObjectRequestFilter& filter,
                                          const InstancedStruct<>& user,
                                          Array<SmartObjectSlotHandle>& out) noexcept;
    // object 하나의 맞는 자리다. 오류: 위와, StaleHandle.
    Result<void> FindSlots(SmartObjectHandle object, const SmartObjectRequestFilter& filter,
                           const InstancedStruct<>& user,
                           Array<SmartObjectSlotHandle>& out) noexcept;
    // slots에서 선택 조건이 거짓인 자리와 없어진 자리를 뺀다. 순서는 남긴다. 켜짐과 예약은 보지
    // 않는다. 오류: 할당 실패(slots는 그대로).
    //
    // 사용 예(evaluateConditions를 끄고 찾은 뒤 가까운 것만 묻는다):
    //   (void)objects.FilterByConditions(nearest, user);
    Result<void> FilterByConditions(Array<SmartObjectSlotHandle>& slots,
                                    const InstancedStruct<>& user) noexcept;

    // --- 입구(5장) ---

    // slot에서 확인을 모두 통과한 첫 입구다. 순서는 우선순위, 그다음 request.selection이다. 예약은
    // 보지 않는다. 오류: StaleHandle(자리나 사용자가 없다), NotFound(쓸 수 있는 입구가 없다),
    // InvalidArgument(사용자의 크기나 filter를 쓸 수 없다), NotReady(navmesh로 옮기는데 navmesh가
    // 없다), 할당 실패.
    //
    // 사용 예:
    //   SmartObjectEntranceRequest request;
    //   request.user = npc;
    //   auto entrance = objects->FindEntrance(claim.Value().slot, request);
    //   if (entrance) { MoveTo(entrance.Value().location.location); }
    Result<SmartObjectEntranceResult>
    FindEntrance(SmartObjectSlotHandle slot, const SmartObjectEntranceRequest& request) noexcept;
    // 앞에서 받은 그 입구만 다시 확인한다. 그 입구가 request.locationType에 맞지 않으면 없는 것과
    // 같다. 오류는 위와, InvalidArgument(그 번호의 입구가 정의에 없다).
    Result<SmartObjectEntranceResult>
    UpdateEntrance(const SmartObjectEntranceHandle& entrance,
                   const SmartObjectEntranceRequest& request) noexcept;
    // 등록하지 않은 definition을 transform에 놓았을 때의 모든 입구와, 쓸 수 있는지다(편집기와 배치
    // 도구). out을 먼저 비운다. 자리 번호 순이고, 자리 안은 고르는 순서다. 이미 놓은 객체면
    // ignoredActor에 그 Actor를 준다. 오류(out은 빈다): 위와, InvalidArgument(유효하지 않은
    // transform).
    static Result<void> QueryEntrances(World& world, const SmartObjectTemplate& definition,
                                       const Transform& transform,
                                       const SmartObjectEntranceRequest& request,
                                       Array<SmartObjectEntranceResult>& out) noexcept;

    // --- 태그·event·자리 값(4.8절) ---

    // 실행 태그를 더하거나 뺀다. 바뀌었으면 참이고 event가 난다. 오류: StaleHandle,
    // InvalidArgument(사전에 없는 태그), 할당 실패.
    Result<bool> AddTag(SmartObjectHandle object, const tags::Tag& tag) noexcept;
    Result<bool> RemoveTag(SmartObjectHandle object, const tags::Tag& tag) noexcept;
    Result<bool> AddSlotTag(SmartObjectSlotHandle slot, const tags::Tag& tag) noexcept;
    Result<bool> RemoveSlotTag(SmartObjectSlotHandle slot, const tags::Tag& tag) noexcept;

    // 자리에 게임 event를 보낸다. payload는 비어도 된다. 오류: StaleHandle.
    Result<void> SendSlotEvent(SmartObjectSlotHandle slot, const tags::Tag& tag,
                               const InstancedStruct<>& payload) noexcept;

    // object의 event를 듣는다. 객체가 없어지면 구독도 없어진다. 앞에서 받은 쪽이 event 안에서
    // 상태를 다시 바꾸면 그 event가 먼저 온다. 그러니 켜짐과 자리 상태는 event의 까닭이 아니라 지금
    // 값(IsEnabled·SlotState)을 물어서 정한다. 오류: StaleHandle, InvalidArgument(빈 delegate),
    // CapacityExceeded, 할당 실패.
    Result<DelegateHandle> Subscribe(SmartObjectHandle object, EventDelegate delegate) noexcept;
    // 구독이 있었으면 참이다.
    bool Unsubscribe(SmartObjectHandle object, DelegateHandle subscription) noexcept;

    // 예약하는 동안의 값을 자리에 둔다. 형식마다 하나고, 같은 형식이면 바꾼다. 예약이 풀리면
    // 사라진다. 오류: StaleHandle, InvalidArgument(빈 값이거나 이 예약의 자리가 아니다), 할당 실패.
    Result<void> SetSlotData(const SmartObjectClaimHandle& claim, InstancedStruct<> data) noexcept;

    // 자리에 둔 T(또는 그 파생)로 fn(const T&)를 부른다. 오류: StaleHandle, NotFound(그 형식이
    // 없다).
    //
    // 사용 예:
    //   (void)objects.ReadSlotData<PathToSlot>(slot, [&](const PathToSlot& path) noexcept {
    //       length = path.length;
    //   });
    template <class T, class Fn>
    Result<void> ReadSlotData(SmartObjectSlotHandle slot, Fn&& fn) const noexcept {
        return ReadFirst<T>(SlotData(slot), fn);
    }

    // 자리의 실행 태그로 fn(const tags::TagIdSet&)를 부른다. 오류: StaleHandle.
    //
    // 사용 예:
    //   (void)objects.ReadSlotTags(slot, [&](const tags::TagIdSet& tags) noexcept {
    //       busy = tags.HasAny(busyTags);
    //   });
    template <class Fn>
    Result<void> ReadSlotTags(SmartObjectSlotHandle slot, Fn&& fn) const noexcept {
        const tags::TagIdSet* const found = SlotTags(slot);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        ReadScope reading(*this);
        fn(*found);
        return Result<void>::Success();
    }

    // 객체의 실행 태그를 같은 방식으로 읽는다. 자리의 태그는 들지 않는다.
    template <class Fn>
    Result<void> ReadTags(SmartObjectHandle object, Fn&& fn) const noexcept {
        const tags::TagIdSet* const found = ObjectTags(object);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        ReadScope reading(*this);
        fn(*found);
        return Result<void>::Success();
    }

    // 정의의 자리 값(SmartObjectSlotDefinition::definitionData)을 같은 방식으로 읽는다.
    template <class T, class Fn>
    Result<void> ReadSlotDefinitionData(SmartObjectSlotHandle slot, Fn&& fn) const noexcept {
        return ReadFirst<T>(SlotDefinitionData(slot), fn);
    }

    // 자리를 예약한 쪽의 사용자 값을 같은 방식으로 읽는다. 비었거나 다른 형식이면 NotFound다.
    template <class T, class Fn>
    Result<void> ReadSlotUser(SmartObjectSlotHandle slot, Fn&& fn) const noexcept {
        return ReadFirst<T>(SlotUser(slot), fn);
    }

    // 객체를 만든 쪽의 값(Create의 ownerData)을 같은 방식으로 읽는다.
    template <class T, class Fn>
    Result<void> ReadOwnerData(SmartObjectHandle object, Fn&& fn) const noexcept {
        return ReadFirst<T>(OwnerData(object), fn);
    }

    // --- 읽기. 옛 handle이면 거짓이나 빈 값이거나, Result면 StaleHandle이다 ---

    // 없애는 중인 객체는 유효하지 않다.
    bool IsValid(SmartObjectHandle object) const noexcept;
    bool IsValid(SmartObjectSlotHandle slot) const noexcept;
    Result<SmartObjectSlotState> SlotState(SmartObjectSlotHandle slot) const noexcept;
    Result<uint32> SlotCount(SmartObjectHandle object) const noexcept;
    // tag이거나 그 하위 태그가 있는지다. 사전에 없는 태그면 거짓이다.
    bool HasTag(SmartObjectHandle object, const tags::Tag& tag) const noexcept;
    bool HasSlotTag(SmartObjectSlotHandle slot, const tags::Tag& tag) const noexcept;
    // 실행 태그가 query에 맞는지다. 옛 handle이면 거짓이다.
    bool MatchesTags(SmartObjectHandle object, const tags::TagQuery& query) const noexcept;
    bool SlotMatchesTags(SmartObjectSlotHandle slot, const tags::TagQuery& query) const noexcept;
    SharedPtr<const SmartObjectTemplate> Definition(SmartObjectHandle object) const noexcept;
    // 묶인 컴포넌트와 그 Actor다. 없으면 null이다.
    ObjectHandle ComponentOf(SmartObjectHandle object) const noexcept;
    ObjectHandle OwnerActor(SmartObjectHandle object) const noexcept;
    Result<Transform> ObjectTransform(SmartObjectHandle object) noexcept;
    // 월드에서 본 자리의 위치와 방향이다.
    Result<Transform> SlotTransform(SmartObjectSlotHandle slot) noexcept;
    // 없애는 중인 것까지 센 객체 수다(시험·진단).
    usize ObjectCount() const noexcept;

    // --- 진단(편집기·디버거·콘솔 명령 — Docs/Design/GameplayDebugger 4.4절) ---

    // 살아 있는 객체를 out 뒤에 등록한 순서로 붙인다(UE DebugGetRuntimeObjects). 오류(out은
    // 그대로다): 할당 실패.
    //
    // 사용 예:
    //   Array<SmartObjectHandle> all(allocator);
    //   if (objects.AppendObjects(all)) {
    //       for (const SmartObjectHandle object : all) { ... objects.IsEnabled(object) ... }
    //   }
    Result<void> AppendObjects(Array<SmartObjectHandle>& out) const noexcept;
    // object를 끈 까닭을 out 뒤에 붙인다. 게임 규칙의 까닭(SmartObjectGameplayReason)이 먼저이고
    // 나머지는 이 World에서 처음 쓴 순서다. 켜져 있으면 아무것도 붙이지 않는다. 태그 사전에 없는
    // 까닭은 빈 태그다. 오류(out은 그대로다): StaleHandle, 할당 실패.
    Result<void> AppendDisabledReasons(SmartObjectHandle object,
                                       Array<tags::Tag>& out) const noexcept;
    // 모음이 남기는 객체의 수다(7.4절).
    usize CollectionEntryCount() const noexcept;
    // 객체와 묶인 컴포넌트의 수다. 시작을 기다리는 컴포넌트는 세지 않는다.
    usize RegisteredComponentCount() const noexcept;
    // 등록한 컴포넌트를 모두 풀고 기억한다. 푼 수를 준다(UE DebugUnregisterAllSmartObjects). 오류:
    // 돌지 않으면 NotReady, 할당 실패, 고치기 금지 구간이면 Busy.
    Result<usize> UnregisterAllComponents() noexcept;
    // 위에서 푼 컴포넌트를 등록한 순서로 다시 등록하고 그 수를 준다. 그사이 없어졌거나 스스로
    // 등록한 것은 뺀다. 오류는 위와 같다.
    Result<usize> RegisterReleasedComponents() noexcept;

    // --- 선택 조건을 만드는 쪽(4.10절) ---

    // object나 slot의 실행 태그가 바뀔 때마다, event보다 먼저 invalidator를 부른다. 조건이 활성화할
    // 때 부르고 비활성화할 때 UnwatchTags로 푼다. 선택 조건 안에서 부를 수 있다. 오류: StaleHandle,
    // 할당 실패.
    //
    // 사용 예:
    //   auto watch = objects.WatchTags(object, context.MakeInvalidator());
    //   ...
    //   objects.UnwatchTags(watch.Value());
    Result<SmartObjectTagWatch> WatchTags(SmartObjectHandle object,
                                          WorldConditionInvalidator invalidator) noexcept;
    Result<SmartObjectTagWatch> WatchSlotTags(SmartObjectSlotHandle slot,
                                              WorldConditionInvalidator invalidator) noexcept;
    // 빈 값이거나 이미 푼 것이면 아무 일도 없다.
    void UnwatchTags(const SmartObjectTagWatch& watch) noexcept;

private:
    // 빌려준 상태나 순회 안이라는 표지다. 있는 동안 고치는 함수는 Busy다.
    class ROCKS_SMARTOBJECTS_API ReadScope {
    public:
        explicit ReadScope(const SmartObjectSubsystem& owner) noexcept;
        ~ReadScope() noexcept;
        ReadScope(const ReadScope&) = delete;
        ReadScope& operator=(const ReadScope&) = delete;

    private:
        const SmartObjectSubsystem& owner_;
    };

    class Search;

    using DataView = Span<const InstancedStruct<>>;

    template <class T, class Fn>
    Result<void> ReadFirst(const Result<DataView>& found, Fn& fn) const noexcept {
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        ReadScope reading(*this);
        for (const InstancedStruct<>& item : found.Value()) {
            if (const T* const value = item.template GetAs<T>()) {
                fn(*value);
                return Result<void>::Success();
            }
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 옛 handle이면 nullptr이다.
    const tags::TagIdSet* SlotTags(SmartObjectSlotHandle slot) const noexcept;
    const tags::TagIdSet* ObjectTags(SmartObjectHandle object) const noexcept;
    Result<DataView> SlotData(SmartObjectSlotHandle slot) const noexcept;
    Result<DataView> SlotDefinitionData(SmartObjectSlotHandle slot) const noexcept;
    Result<DataView> SlotUser(SmartObjectSlotHandle slot) const noexcept;
    Result<DataView> OwnerData(SmartObjectHandle object) const noexcept;

    // 고치기 금지 구간이면 Error 뒤 Busy다. operation은 로그에 적을 함수 이름이다.
    Result<void> CheckWritable(const char* operation) const noexcept;
    // 위와, 새로 만들거나 예약할 수 있는 때인지다.
    Result<void> CheckRunning(const char* operation) const noexcept;

    // 없애는 중인 객체도 찾는다. 다음에 객체를 더하거나 콜백을 부르기 전까지 유효하다.
    SmartObjectRuntime* FindAny(SmartObjectHandle object) const noexcept;
    // 없애는 중이면 nullptr이다.
    SmartObjectRuntime* FindLive(SmartObjectHandle object) const noexcept;
    SmartObjectSlotRuntime* FindAnySlot(SmartObjectSlotHandle slot) const noexcept;
    SmartObjectSlotRuntime* FindLiveSlot(SmartObjectSlotHandle slot) const noexcept;
    // claim이 지금 쥔 자리다. 오류: StaleHandle, InvalidArgument.
    Result<SmartObjectSlotRuntime*> FindClaimed(const SmartObjectClaimHandle& claim) const noexcept;

    Result<SmartObjectHandle> Insert(SharedPtr<const SmartObjectTemplate> definition,
                                     const Transform& transform, InstancedStruct<> ownerData,
                                     ObjectHandle component) noexcept;
    Result<void> RegisterNow(SmartObjectComponent& component) noexcept;
    void RegisterPending() noexcept;
    // 모아 둔 것을 등록하고 콘솔 명령을 받는다.
    void Start() noexcept;
    // 객체를 모두 없앤다. canStartAgain이면 컴포넌트를 다시 모은다.
    void Stop(bool canStartAgain) noexcept;
    // CVar smart_object.draw를 켰으면 객체의 상자를 그린다.
    static void DrawBounds(World& world, ObjectHandle, LineBatcher& out) noexcept;

    // 시작하면서 모아 둔 모음을 등록 순서로 만든다.
    void AddPendingCollections() noexcept;
    Result<void> AddCollection(SmartObjectCollectionComponent& collection) noexcept;
    // entry가 가리키는 컴포넌트의 고정 id다. levelInstance는 모음의 레벨 인스턴스 GUID다.
    static Guid EntryId(const SmartObjectCollectionEntry& entry,
                        const Guid& levelInstance) noexcept;
    // id의 객체를 component와 묶는다. 정의가 다르면 Warning 뒤 그 객체를 없애고, 남기던 모음을
    // collection에 준다. 묶었으면 참이다.
    Result<bool> BindToCollection(const Guid& id, SmartObjectComponent& component,
                                  ObjectHandle& collection) noexcept;
    // 묶이지 않은 object를 component와 묶고 알린다.
    Result<void> Bind(SmartObjectHandle object, SmartObjectComponent& component) noexcept;
    // 모음의 객체에서 컴포넌트를 풀고 점유한 자리를 중단한다. 예약은 남는다.
    void Detach(SmartObjectHandle object) noexcept;
    // 부르는 쪽이 byCollectionId의 자리를 잡아 둔다.
    void LinkCollectionId(SmartObjectHandle object, const Guid& id,
                          ObjectHandle collection) noexcept;

    void DestroyNow(SmartObjectHandle object) noexcept;
    // 조건을 끝내고 컴포넌트를 푼다. 알림을 받은 쪽이 object를 없앴으면 거기서 그친다.
    void Unbind(SmartObjectHandle object) noexcept;
    // 객체와 자리의 조건을 활성화한다. 실패한 것은 평가할 때 다시 한다.
    void ActivateConditions(SmartObjectHandle object) noexcept;
    void DeactivateConditions(SmartObjectHandle object) noexcept;
    // slot이 IndexNone이면 객체의 태그다.
    Result<SmartObjectTagWatch> AddWatch(SmartObjectHandle object, usize slot,
                                         WorldConditionInvalidator invalidator) noexcept;

    // slot을 user가 쥔 채면 알리고 비운다(4.5절 중단).
    void Interrupt(SmartObjectSlotHandle slot, SmartObjectUserHandle user) noexcept;
    // 자리를 비우고 SlotReleased를 보낸다.
    void FreeSlot(SmartObjectSlotHandle slot) noexcept;
    // 예약할 수 있는지와, 빼앗아야 하는지다. 오류: StaleHandle, NotReady, Busy.
    Result<bool> CheckClaim(SmartObjectSlotHandle slot,
                            SmartObjectClaimPriority priority) const noexcept;

    Result<void> SetReasonBit(SmartObjectHandle object, uint32 reason, bool enabled) noexcept;
    // reason의 bit 번호다. 처음 보는 까닭이면 IndexNone이다.
    usize FindReason(const tags::Tag& reason) const noexcept;
    Result<uint32> FindOrAddReason(const tags::Tag& reason) noexcept;
    // 알린 값과 지금 값이 다르면 알린다.
    void AnnounceEnabled(SmartObjectHandle object) noexcept;
    void AnnounceSlotEnabled(SmartObjectSlotHandle slot) noexcept;

    Result<bool> ChangeTag(SmartObjectHandle object, SmartObjectSlotHandle slot,
                           const tags::Tag& tag, bool add) noexcept;
    // actor의 객체마다 fn(SmartObjectHandle) -> Result<void>를 부르고, 성공한 수를 준다.
    template <class Fn>
    Result<uint32> ForActorObjects(ObjectHandle actor, Fn&& fn) noexcept;
    // firstOnly면 첫 결과에서 멈춘다.
    Result<void> FindInBox(const Box<double>& box, const SmartObjectRequestFilter& filter,
                           const InstancedStruct<>& user, bool firstOnly,
                           Array<SmartObjectSlotHandle>& out) noexcept;

    // only가 nullptr이면 모든 입구에서 찾는다.
    Result<SmartObjectEntranceResult>
    FindEntranceOf(SmartObjectSlotHandle slot, const SmartObjectEntranceHandle* only,
                   const SmartObjectEntranceRequest& request) noexcept;

    // 컴포넌트에, 이어서 구독자에게 보낸다. 부르고 나면 앞에서 찾은 포인터는 무효다.
    void Send(const SmartObjectEvent& event) noexcept;
    void SendSlot(SmartObjectSlotHandle slot, SmartObjectChangeReason reason,
                  const InstancedStruct<>* payload = nullptr) noexcept;

    // actor의 SmartObjectComponent들이 가진 객체를 out 뒤에 더한다. 오류: actor가 이 World의
    // Actor가 아님, 할당 실패.
    Result<void> AppendActorObjects(ObjectHandle actor,
                                    Array<SmartObjectHandle>& out) const noexcept;

    // 움직인 컴포넌트의 지금 위치를 읽는다. 색인은 고치지 않는다.
    void RefreshTransform(SmartObjectRuntime& object) const noexcept;
    void FlushMoves() noexcept;
    // 색인을 옮기지 못했으면 거짓이다.
    bool FlushMove(SmartObjectRuntime* object) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    UniquePtr<SmartObjectWorldState> state_;
    UniquePtr<detail::SmartObjectDrawSource> drawSource_;
    mutable uint32 readDepth_ = 0;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::SmartObjectSubsystem, ROCKS_SMARTOBJECTS_API)
