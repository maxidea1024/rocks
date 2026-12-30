#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameInstance.h>
#include <ModularGameplay/ActorExtensionTypes.h>
#include <ModularGameplay/ComponentRequestHandle.h>
#include <ModularGameplay/ExtensionHandlerHandle.h>
#include <ModularGameplay/InitStateTypes.h>
#include <ModularGameplay/InitStateWatchHandle.h>

namespace rocks {

namespace detail {
class ActorExtensionState;
class ActorInitStates;
struct InitStateWatch;
} // namespace detail

namespace tags {
class TagDictionary;
} // namespace tags

// 게임 기능이 Actor 클래스에 컴포넌트를 붙이고 Actor의 등장과 퇴장을 듣게 하는 관리자다(UE
// UGameFrameworkComponentManager — Docs/Design/ModularGameplay 3장 MG2). 수신하겠다고 알린
// Actor에만 작용한다. 한 Actor의 기능들이 서로를 기다리며 초기화하는 상태도 여기서 관리한다(4장
// MG3 — 이쪽은 수신하지 않는 Actor도 쓴다). ModularGameplay 모듈이 목록에 올리므로
// GameInstanceConfig::moduleSubsystems를 켠 게임은 링크만 하면 된다. 요청과 처리기는 맵을 바꿔도
// 남고, 수신 Actor 기록은 World가 닫힐 때 비운다.
//
// 사용 예(기능 쪽):
//   auto* extensions = GetGameInstanceSubsystem<ActorExtensionSubsystem>(world);
//   auto request = extensions->AddComponentRequest(ObjectTypeIdOf<HeroPawn>(),
//                                                  ObjectTypeIdOf<InventoryComponent>());
//   if (request) { inventory_ = Move(request.Value()); } // 놓으면 떼어진다
//
// 수신하는 Actor 쪽은 ActorExtensionReceiver.h를 본다.
//
// 스레드: 게임 스레드 전용이다.
class ROCKS_MODULARGAMEPLAY_API ActorExtensionSubsystem final : public GameInstanceSubsystem {
public:
    ActorExtensionSubsystem() noexcept;
    ~ActorExtensionSubsystem() override;

    static GameInstanceSubsystemType Type() noexcept;

    // world가 지금 확장을 받는 게임 World인지다. GameInstance가 연 미리보기·편집 World는 이
    // Subsystem을 찾을 수 있지만 받지 않는다. 거짓이면 아래 World를 받는 함수가 InvalidArgument다.
    bool IsAttachedTo(const World& world) const noexcept;

    // actor를 수신 Actor로 넣는다. Actor의 클래스부터 Actor 바로 아래까지 부모를 올라가며, 단계마다
    // 그 클래스의 요청을 등록 순서로 붙이고 그 클래스의 처리기에 ExtensionReceiverAdded를 보낸다.
    // Actor 자신에 단 처리기가 마지막이다.
    // 컴포넌트 하나를 붙이지 못하면 Error 로그를 남기고 나머지를 계속한다. 오류: 게임 World가
    // 아니면 InvalidArgument, 이미 수신 중이면 AlreadyExists, 이 World의 Actor가 아니면
    // StaleHandle, 파괴 대기면 Destroyed, 할당 실패 OutOfMemory.
    Result<void> AddReceiver(World& world, ObjectHandle actor) noexcept;

    // 수신을 그만둔다: 단계마다 이 관리자가 만든 컴포넌트를 파괴 요청하고
    // ExtensionReceiverRemoved를 보낸다. 재생성(타입 다시 읽기)으로 끝나는 Actor면 새 Actor가
    // 이어받도록 기록을 남기고 아무것도 보내지 않는다. 수신을 시작한 뒤 OnAwake가 실패를 돌려주는
    // Actor는 OnDestroy를 받지 않으므로 그 전에 부른다. 오류: 게임 World가 아니면 InvalidArgument,
    // 수신 중이 아니면 NotFound.
    Result<void> RemoveReceiver(World& world, ObjectHandle actor) noexcept;

    // actor가 수신 중인지다.
    bool IsReceiver(ObjectHandle actor) const noexcept;

    // receiverClass(파생 포함)의 수신 Actor마다 componentClass를 하나 붙인다. 지금 있는 수신
    // Actor에는 바로, 나중 것에는 수신할 때 붙인다. 같은 두 클래스의 요청은 수를 세며 컴포넌트는
    // 하나다. root가 있는 Actor에서 SceneComponent는 root에 붙는다. 아직 등록되지 않은 클래스도
    // 받는다 — 붙일 때까지 등록되지 않으면 Error 로그다. 오류: 빈 클래스, 수신 클래스가 Actor
    // 자신이거나 그 파생이 아님, 컴포넌트 클래스가 Component 파생이 아니거나 추상, 같은 두 클래스의
    // 요청이 다른 flags로 이미 있음 InvalidArgument, 할당 실패 OutOfMemory.
    Result<ComponentRequestHandle>
    AddComponentRequest(TypeId receiverClass, TypeId componentClass,
                        ComponentRequestFlags flags = ComponentRequestFlags::None) noexcept;

    // receiverClass(파생 포함) 수신 Actor의 event를 듣는다. 이미 있는 수신 Actor마다
    // ExtensionHandlerAdded를 이 처리기에만 바로 부른다. 요청과 달리 Actor 자신도 된다 — 모든 수신
    // Actor를 듣고, 파생 클래스의 처리기보다 늦게 듣는다. 오류: 빈 처리기, 빈 클래스, Actor 파생이
    // 아님 InvalidArgument, 할당 실패 OutOfMemory.
    //
    // 사용 예:
    //   auto handler = ExtensionHandler::TryCreate(
    //       allocator, [this](World& world, ObjectHandle actor, tags::TagId event) noexcept {
    //           if (event == ExtensionActorReady.Id()) { GiveAbilities(world, actor); }
    //       });
    //   if (handler) {
    //       auto added = extensions->AddExtensionHandler(ObjectTypeIdOf<HeroPawn>(),
    //                                                    Move(handler.Value()));
    //   }
    Result<ExtensionHandlerHandle> AddExtensionHandler(TypeId receiverClass,
                                                       ExtensionHandler&& handler) noexcept;

    // actor의 클래스부터 Actor까지 부모로 올라가며 그 클래스의 처리기를 등록 순서로 부른다. 오류:
    // 게임 World가 아니거나 빈 태그면 InvalidArgument, 수신 중이 아니면 NotFound, 처리기 깊이가
    // MaxExtensionEventDepth를 넘으면 CapacityExceeded(Error 로그), 할당 실패 OutOfMemory.
    Result<void> SendExtensionEvent(World& world, ObjectHandle actor, tags::TagId event) noexcept;

    // --- 초기화 상태(4장) ---
    //
    // 기능 하나는 (Actor, 이름)이고 게임이 정한 순서의 상태 하나를 갖는다. 보통 직접 부르지 않고
    // IInitStateParticipant와 InitStateParticipation을 쓴다.
    //
    // 사용 예(게임을 시작할 때 순서를 정한다):
    //   (void)extensions->RegisterInitState(InitStateSpawned.Id(), InitStatePlacement::Last);
    //   (void)extensions->RegisterInitState(InitStateGameplayReady.Id(), InitStatePlacement::Last);
    //   (void)extensions->RegisterInitState(InitStateDataAvailable.Id(), InitStatePlacement::After,
    //                                       InitStateSpawned.Id());

    // 순서에 state를 넣는다. 순서는 게임이 끝날 때까지 남는다. 오류: 빈 태그, First·Last에 기준을
    // 주거나 Before·After에 주지 않음 InvalidArgument, 이미 있으면 AlreadyExists, 기준이 순서에
    // 없으면 NotFound, 할당 실패.
    Result<void> RegisterInitState(tags::TagId state, InitStatePlacement placement,
                                   tags::TagId relativeTo = {}) noexcept;

    // 순서에서 state가 relative와 같거나 뒤인지다. relative가 비면 늘 참이고, state만 비면
    // 거짓이다. 순서에 없는 태그가 있으면 둘이 같아도 거짓이다(처음 한 번 Warning).
    bool IsInitStateAtOrAfter(tags::TagId state, tags::TagId relative) const noexcept;

    // actor의 feature를 만들거나 구현 객체를 바꾼다. 상태는 그대로이고 알리지 않는다. implementer는
    // 이 World의 Actor나 Component이거나 null이다. 오류: 게임 World가 아니거나 빈 이름이면
    // InvalidArgument, actor나 implementer가 없으면 StaleHandle, actor가 파괴 대기면 Destroyed,
    // 할당 실패.
    Result<void> RegisterFeatureImplementer(World& world, ObjectHandle actor, Name feature,
                                            ObjectHandle implementer) noexcept;

    // feature를 state로 옮기고 감시자에게 알린다. 없던 기능이면 만든다. 같은 상태로도, 앞의
    // 상태로도 옮길 수 있고 그때마다 알린다. 감시 처리기 안에서 부르면 알림은 지금 알림이 모두
    // 끝난 뒤에 간다. 오류: RegisterFeatureImplementer와 같고, 순서에 없는 상태면
    // InvalidArgument다. 실패하면 상태도 그대로다.
    Result<void> ChangeFeatureInitState(World& world, ObjectHandle actor, Name feature,
                                        ObjectHandle implementer, tags::TagId state) noexcept;

    // implementer가 구현한 actor의 기능을 모두 지운다(구현 객체가 이미 사라진 기능도). 없으면
    // 성공이다. 오류: 게임 World가 아니거나 implementer가 null이면 InvalidArgument.
    Result<void> RemoveFeatureImplementer(World& world, ObjectHandle actor,
                                          ObjectHandle implementer) noexcept;

    // actor의 기능과 감시를 모두 지우고 남은 알림도 버린다. RemoveReceiver도 이것을 한다. 오류:
    // 게임 World가 아니면 InvalidArgument.
    Result<void> RemoveActorFeatures(World& world, ObjectHandle actor) noexcept;

    // feature의 지금 상태다. 없는 기능이거나 등록만 했으면 비어 있다.
    tags::TagId InitStateOf(ObjectHandle actor, Name feature) const noexcept;
    // feature가 state나 그 뒤에 있는지다.
    bool HasFeatureReachedInitState(ObjectHandle actor, Name feature,
                                    tags::TagId state) const noexcept;
    // excluding을 뺀 모든 기능이 state나 그 뒤에 있는지다. 기능이 하나도 없으면 거짓이다.
    bool HaveAllFeaturesReachedInitState(ObjectHandle actor, tags::TagId state,
                                         Name excluding = {}) const noexcept;
    // required(비면 조건 없음)에 이른 feature의 구현 객체다. 없거나 사라졌으면 null이다.
    ObjectHandle ImplementerOf(ObjectHandle actor, Name feature,
                               tags::TagId required = {}) const noexcept;
    // required에 이른 기능의 살아 있는 구현 객체를 등록 순서로 out에 더한다. 오류: 할당 실패.
    Result<void> FeatureImplementers(ObjectHandle actor, tags::TagId required, Name excluding,
                                     Array<ObjectHandle>& out) const noexcept;

    // actor의 기능(excluding 제외)을 구현한 IInitStateParticipant마다 CheckDefaultInitialization을
    // 부른다. 그 안에서 다시 부르면 바로 돌아가고, 그 사이 상태가 바뀌었으면 바깥 부름이 모든
    // 참여자를 한 번 더 돈다. 오류: 게임 World가 아니면 InvalidArgument, 할당 실패.
    Result<void> CheckInitStateParticipants(World& world, ObjectHandle actor,
                                            Name excluding = {}) noexcept;

    // actor의 feature(비면 모든 기능)가 required(비면 모든 상태)나 그 뒤로 바뀔 때마다 handler를
    // 부른다. callIfReached면 이미 그런 기능마다 등록 직후 한 번 부른다 — 다른 처리기 안이면 지금
    // 알림이 모두 끝난 뒤다. 등록하기 전에 바뀐 것은 알리지 않는다. 오류: 게임 World가 아니거나 빈
    // 처리기면 InvalidArgument, actor가 없으면 StaleHandle, 파괴 대기면 Destroyed, 할당 실패.
    // 처리기 안에서 Engine을 바로 끝내지 않는다(프레임 끝에 끝내도록 요청한다).
    //
    // 사용 예:
    //   auto handler = InitStateHandler::TryCreate(
    //       allocator, [this](const InitStateChange& change) noexcept { ShowHud(change.actor); });
    //   auto watching = extensions->WatchActorInitState(world, hero, Name("PawnData"),
    //                                                   InitStateGameplayReady.Id(),
    //                                                   Move(handler.Value()), true);
    Result<InitStateWatchHandle> WatchActorInitState(World& world, ObjectHandle actor, Name feature,
                                                     tags::TagId required,
                                                     InitStateHandler&& handler,
                                                     bool callIfReached) noexcept;

    // actorClass와 그 파생의 모든 Actor를 본다(Actor 자신도 된다). feature는 비워도 된다. 맵을
    // 바꿔도 남는다. 한 변화는 Actor 감시자, 클래스 감시자(파생 클래스부터) 순서로 듣는다. 오류: 빈
    // 처리기, 빈 클래스, Actor 파생이 아님 InvalidArgument, 할당 실패.
    Result<InitStateWatchHandle> WatchClassInitState(TypeId actorClass, Name feature,
                                                     tags::TagId required,
                                                     InitStateHandler&& handler,
                                                     bool callIfReached) noexcept;

    // 기능 코드가 처리기를 만들 때 쓸 수 있는 게임의 allocator다. Initialize 뒤에만 부른다.
    Allocator& GetAllocator() const noexcept {
        return *allocator_;
    }

    // 요청, 처리기, 수신 Actor, 상태 순서와 기능을 사람이 읽는 글로 더한다(콘솔 명령
    // game.dumpextensions).
    Result<void> Describe(StringBuilderBase& text) const noexcept;

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;
    void OnInstanceTick(GameInstance& game) noexcept override;

private:
    friend class InitStateParticipation;

    // 참여자를 한 바퀴 돈다.
    Result<void> CheckParticipantsOnce(World& world, ObjectHandle actor, Name excluding) noexcept;
    // ChangeFeatureInitState를 부르기 전에 인자를 본다(detail::ActorInitStates::CheckStep).
    Result<void> CheckInitStateStep(World& world, ObjectHandle actor, Name feature,
                                    ObjectHandle implementer, tags::TagId state) const noexcept;
    Result<InitStateWatchHandle>
    MakeHandle(Result<SharedPtr<detail::InitStateWatch>>&& watch) noexcept;

    SharedPtr<detail::ActorExtensionState> state_;
    SharedPtr<detail::ActorInitStates> initStates_;
    Allocator* allocator_ = nullptr;
    const tags::TagDictionary* tags_ = nullptr;
};

} // namespace rocks

// 게임 모듈이 GetGameInstanceSubsystem<ActorExtensionSubsystem>(world)로 찾으므로 모듈 사이에 같은
// 키를 쓴다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ActorExtensionSubsystem, ROCKS_MODULARGAMEPLAY_API)
