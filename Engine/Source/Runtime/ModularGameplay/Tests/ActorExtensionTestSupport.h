#pragma once

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/GameInstanceClient.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Actor.h>
#include <World/Component.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// ActorExtensionSubsystem 시험이 함께 쓰는 Actor·컴포넌트와 게임이다(Docs/Design/ModularGameplay
// 3.8절, MG2).
namespace rocks::test::actor_extension {

// 깨어날 때 수신을 시작하고 사라질 때 그만두는 Actor다.
class HeroActor : public Actor {
    ROCKS_NATIVE_TYPE(HeroActor, Actor, 0x1f6b0a9d43c78e52ull, 0xa7d10c5e82f4963bull)

public:
    explicit HeroActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override;
    void OnDestroy(EndPlayReason) noexcept override;

    // 수신하기 전에 부른다(먼저 놓인 컴포넌트를 만든다).
    using Prepare = Result<void> (*)(HeroActor& hero) noexcept;
    static inline Prepare prepare = nullptr;
    // 참이면 RemoveExtensionReceiver를 부르지 않는다.
    static inline bool forgetsToRemove = false;
};

class SquireActor final : public HeroActor {
    ROCKS_NATIVE_TYPE(SquireActor, HeroActor, 0x2a7c1bae54d89f63ull, 0xb8e21d6f93051a4cull)

public:
    explicit SquireActor(Allocator& allocator) noexcept : HeroActor(allocator) {
    }
};

// HeroActor와 관계없는 수신 Actor다.
class CartActor final : public Actor {
    ROCKS_NATIVE_TYPE(CartActor, Actor, 0x3b8d2cbf65e9a074ull, 0xc9f32e70a4162b5dull)

public:
    explicit CartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> OnAwake() noexcept override;
    void OnDestroy(EndPlayReason) noexcept override;
};

// 수신하지 않는 Actor다.
class RockActor final : public Actor {
    ROCKS_NATIVE_TYPE(RockActor, Actor, 0x4c9e3dc076fab185ull, 0xda043f81b5273c6eull)

public:
    explicit RockActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

class BasePart : public Component {
    ROCKS_NATIVE_TYPE(BasePart, Component, 0x5daf4ed1870bc296ull, 0xeb155092c6384d7full)

public:
    explicit BasePart(Allocator& allocator) noexcept : Component(allocator) {
    }
};

class Part : public BasePart {
    ROCKS_NATIVE_TYPE(Part, BasePart, 0x6eb05fe2981cd3a7ull, 0xfc2661a3d7495e80ull)

public:
    explicit Part(Allocator& allocator) noexcept : BasePart(allocator) {
    }

    Result<void> OnAwake() noexcept override {
        return onAwake != nullptr ? onAwake(*this) : Result<void>::Success();
    }

    using Hook = Result<void> (*)(Part& part) noexcept;
    static inline Hook onAwake = nullptr;
};

class SpecialPart final : public Part {
    ROCKS_NATIVE_TYPE(SpecialPart, Part, 0x7fc160f3a92de4b8ull, 0x0d3772b4e85a6f91ull)

public:
    explicit SpecialPart(Allocator& allocator) noexcept : Part(allocator) {
    }
};

// 다른 기능의 컴포넌트다.
class ExtraPart final : public Component {
    ROCKS_NATIVE_TYPE(ExtraPart, Component, 0x80d27104ba3ef5c9ull, 0x1e4883c5f96b70a2ull)

public:
    explicit ExtraPart(Allocator& allocator) noexcept : Component(allocator) {
    }
};

class ScenePart final : public SceneComponent {
    ROCKS_NATIVE_TYPE(ScenePart, SceneComponent, 0x91e38215cb4f06daull, 0x2f5994d60a7c81b3ull)

public:
    explicit ScenePart(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }
};

// Actor마다 하나만 두는 컴포넌트다.
class SinglePart final : public Component {
    ROCKS_NATIVE_TYPE(SinglePart, Component, 0xb3f5a437ed6128fcull, 0x417bb6f82c9ea3d5ull)

public:
    explicit SinglePart(Allocator& allocator) noexcept : Component(allocator) {
    }

    ComponentTypeRules TypeRules() const noexcept override {
        ComponentTypeRules rules;
        rules.unique = true;
        return rules;
    }
};

// 등록하지 않는 컴포넌트다.
class UnregisteredPart final : public Component {
    ROCKS_NATIVE_TYPE(UnregisteredPart, Component, 0xa2f49326dc5017ebull, 0x306aa5e71b8d92c4ull)

public:
    explicit UnregisteredPart(Allocator& allocator) noexcept : Component(allocator) {
    }
};

// 위의 Actor와 컴포넌트를 등록한다(UnregisteredPart 제외).
Result<void> RegisterExtensionTypes(TypeRegistry& types) noexcept;

// 등록하고 token을 등록한 순서대로 tokens 끝에 더한다. 기반 모듈을 먼저 내리는 쪽은 이것을 역순으로
// 등록 해제한다. 실패해도 그때까지의 token은 남는다.
Result<void> RegisterExtensionTypes(TypeRegistry& types,
                                    Array<TypeRegistrationToken>& tokens) noexcept;

// world의 actor에 있는 type(파생 포함)의 컴포넌트 수다(파괴를 요청한 것 제외).
uint32 CountComponents(World& world, ObjectHandle actor, TypeId type) noexcept;

// 모든 범주의 Error와 Warning을 센다.
class ExtensionLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override;

    uint32 errors = 0;
    uint32 warnings = 0;
    char last[256] = {};
};

struct ExtensionLogs {
    ExtensionLogs() noexcept;

    // 지난 확인 뒤 Error나 Warning이 정확히 이만큼이고 비운다.
    bool Took(uint32 errors, uint32 warnings = 0) noexcept;

    SystemAllocator allocator;
    ExtensionLogSink sink;
    LogSystem logs;
    // 설치하면 앞에서 버린 기록 수를 바로 알리므로 먼저 시작한다.
    bool started;
    LogInstallScope installed;
};

// 정한 순번의 할당 하나를 실패시킨다.
class FailingAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override;
    Result<void> Deallocate(void* address) noexcept override;

    // 지금부터 number번째(1부터) 할당이 실패한다. 0이면 실패하지 않는다.
    void FailAt(uint32 number) noexcept {
        remaining = number;
        failed = false;
    }

    SystemAllocator inner;
    uint32 remaining = 0;
    bool failed = false;
};

// 처리기가 받은 event를 "<처리기><event>"로 쓴다. event는 A(수신 시작), R(수신 끝), +(처리기 등록),
// -(처리기 해제), !(ActorReady)다.
struct EventTrace {
    void Add(char handler, tags::TagId event) noexcept;
    // text와 같은지 보고 비운다.
    bool Took(const char* expected) noexcept;

    char text[128] = {};
    uint32 length = 0;
};

// ActorExtensionSubsystem이 있는 게임 하나다.
struct ExtensionGame {
    ExtensionGame() noexcept;
    ~ExtensionGame();

    Result<void> Start() noexcept;
    // 게임을 끝낸다. allocator는 남으므로 handle이 게임보다 오래 사는 일을 시험할 수 있다. 소멸자도
    // 부른다.
    void End() noexcept;
    // 맵을 바꾼다.
    Result<void> OpenAnotherWorld(WorldKind kind = WorldKind::Game) noexcept;
    World& Current() noexcept;

    ActorExtensionSubsystem& Extensions() noexcept {
        return *GetGameInstanceSubsystem<ActorExtensionSubsystem>(Current());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        return SpawnType(ObjectTypeIdOf<T>());
    }

    ObjectHandle SpawnType(TypeId type) noexcept;

    // actor에 있는 type(파생 포함)의 컴포넌트 수다(파괴를 요청한 것 제외).
    uint32 CountType(ObjectHandle actor, TypeId type) noexcept;

    template <class T>
    uint32 Count(ObjectHandle actor) noexcept {
        return CountType(actor, ObjectTypeIdOf<T>());
    }

    template <class Receiver, class Requested>
    ComponentRequestHandle
    Request(ComponentRequestFlags flags = ComponentRequestFlags::None) noexcept {
        auto made = Extensions().AddComponentRequest(ObjectTypeIdOf<Receiver>(),
                                                     ObjectTypeIdOf<Requested>(), flags);
        return made ? Move(made.Value()) : ComponentRequestHandle{};
    }

    // trace에 name으로 기록하는 처리기를 단다.
    ExtensionHandlerHandle Listen(TypeId receiverClass, char name, EventTrace& trace) noexcept;

    template <class Callable>
    ExtensionHandlerHandle ListenWith(TypeId receiverClass, Callable&& callable) noexcept {
        auto handler = ExtensionHandler::TryCreate(allocator, Forward<Callable>(callable));
        if (!handler) {
            return {};
        }

        auto added = Extensions().AddExtensionHandler(receiverClass, Move(handler.Value()));
        return added ? Move(added.Value()) : ExtensionHandlerHandle{};
    }

    // 진단 글에 text가 있는지다. 없으면 글을 보인다.
    bool Describes(const char* text) noexcept;

    FailingAllocator allocator;
    GameInstanceConfig game;
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

} // namespace rocks::test::actor_extension
