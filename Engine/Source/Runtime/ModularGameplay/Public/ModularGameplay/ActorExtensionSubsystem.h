#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/GameInstance.h>
#include <ModularGameplay/ActorExtensionTypes.h>
#include <ModularGameplay/ComponentRequestHandle.h>
#include <ModularGameplay/ExtensionHandlerHandle.h>

namespace rocks {

namespace detail {
class ActorExtensionState;
} // namespace detail

// 게임 기능이 Actor 클래스에 컴포넌트를 붙이고 Actor의 등장과 퇴장을 듣게 하는 관리자다(UE
// UGameFrameworkComponentManager — Docs/Design/ModularGameplay 3장 MG2). 수신하겠다고 알린
// Actor에만 작용한다. ModularGameplay 모듈이 목록에 올리므로 GameInstanceConfig::moduleSubsystems를
// 켠 게임은 링크만 하면 된다. 요청과 처리기는 맵을 바꿔도 남고, 수신 Actor 기록은 World가 닫힐 때
// 비운다.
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
    // ExtensionHandlerAdded를 이 처리기에만 바로 부른다. 오류: 빈 처리기, 빈 클래스, 수신 클래스가
    // Actor 자신이거나 그 파생이 아님 InvalidArgument, 할당 실패 OutOfMemory.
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

    // actor의 클래스부터 부모로 올라가며 그 클래스의 처리기를 등록 순서로 부른다. 오류: 게임
    // World가 아니거나 빈 태그면 InvalidArgument, 수신 중이 아니면 NotFound, 처리기 깊이가
    // MaxExtensionEventDepth를 넘으면 CapacityExceeded(Error 로그), 할당 실패 OutOfMemory.
    Result<void> SendExtensionEvent(World& world, ObjectHandle actor, tags::TagId event) noexcept;

    // 요청, 처리기, 수신 Actor를 사람이 읽는 글로 더한다(콘솔 명령 game.dumpextensions).
    Result<void> Describe(StringBuilderBase& text) const noexcept;

    Result<void> Initialize(GameInstance& game) noexcept override;
    void Deinitialize(GameInstance& game) noexcept override;
    Result<void> OnWorldOpening(GameInstance& game, World& world,
                                const MapDesc& map) noexcept override;
    void OnWorldClosing(GameInstance& game, World& world) noexcept override;
    void OnInstanceTick(GameInstance& game) noexcept override;

private:
    SharedPtr<detail::ActorExtensionState> state_;
};

} // namespace rocks

// 게임 모듈이 GetGameInstanceSubsystem<ActorExtensionSubsystem>(world)로 찾으므로 모듈 사이에 같은
// 키를 쓴다.
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::ActorExtensionSubsystem, ROCKS_MODULARGAMEPLAY_API)
