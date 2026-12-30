#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <stdio.h>
#include <string.h>

// Actor 관찰자 시험이다(Docs/Design/EngineRuntime 44.13절): 알림의 종류와 시점, 꺼진 Actor와
// 준비되지 않은 Actor, Component 더하기와 정리의 모든 길, 관찰자 여럿과 알림 도중의 더하기·빼기.
namespace rocks::test::world_actor_observer_tests_file {

namespace {

constexpr double ObserverStep = 1.0 / 60.0;
constexpr usize ObserverMaxEvents = 48;

struct ObserverEvent {
    const char* text = "";
    ObjectHandle actor;
    ObjectHandle component;
};

// hook과 관찰자가 함께 적는 한 줄 기록이다(서로의 순서를 본다).
ObserverEvent observerEvents[ObserverMaxEvents];
usize observerEventCount = 0;

void ObserverRecord(const char* text, ObjectHandle actor = {},
                    ObjectHandle component = {}) noexcept {
    if (observerEventCount < ObserverMaxEvents) {
        observerEvents[observerEventCount++] = {text, actor, component};
    }
}

template <usize Count>
bool ObserverEventsAre(const char* const (&expected)[Count]) noexcept {
    bool same = observerEventCount == Count;
    for (usize index = 0; same && index < Count; ++index) {
        same = strcmp(observerEvents[index].text, expected[index]) == 0;
    }

    if (!same) {
        for (usize index = 0; index < observerEventCount; ++index) {
            printf("  event[%u] = %s\n", static_cast<uint32>(index), observerEvents[index].text);
        }
    }

    observerEventCount = 0;
    return same;
}

bool ObserverHeardNothing() noexcept {
    return observerEventCount == 0;
}

class ObserverComponent final : public Component {
    ROCKS_NATIVE_TYPE(ObserverComponent, Component, 0x3f7b1c86e2d94a05ull, 0xb8c60d7e19f3a254ull)

public:
    using Component::Component;

    // 다음에 깨어나는 Component가 할 일이다.
    enum class AwakeAction : uint8 {
        Nothing,
        Fail,
        DestroySelf,
        DestroyOwner
    };
    static inline AwakeAction awakeAction = AwakeAction::Nothing;

    Result<void> OnAwake() noexcept override {
        ObserverRecord("c.awake");
        switch (awakeAction) {
        case AwakeAction::Nothing:
            break;
        case AwakeAction::Fail:
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        case AwakeAction::DestroySelf:
            CHECK(GetWorld().DestroyComponent(Handle()));
            break;
        case AwakeAction::DestroyOwner:
            CHECK(GetWorld().DestroyActor(GetOwner()));
            break;
        }

        return Result<void>::Success();
    }

    void OnStart() noexcept override {
        ObserverRecord("c.start");
    }

    void OnDestroy(EndPlayReason) noexcept override {
        ObserverRecord("c.destroy");
    }
};

class ObserverActor final : public Actor {
    ROCKS_NATIVE_TYPE(ObserverActor, Actor, 0x91d4a7e35c0f6b28ull, 0x6e2a8b50f7d1c934ull)

public:
    explicit ObserverActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    static inline bool ready = true;

    bool IsReadyToStart() const noexcept override {
        return ready;
    }

    void OnStart() noexcept override {
        ObserverRecord("a.start");
    }

    void OnDestroy(EndPlayReason) noexcept override {
        ObserverRecord("a.destroy");
    }
};

const char* ObserverText(ActorNoticeKind kind) noexcept {
    switch (kind) {
    case ActorNoticeKind::Placed:
        return "placed";
    case ActorNoticeKind::Starting:
        return "starting";
    case ActorNoticeKind::Started:
        return "started";
    case ActorNoticeKind::Ending:
        return "ending";
    case ActorNoticeKind::Ended:
        return "ended";
    case ActorNoticeKind::OwnerChanged:
        return "owner";
    case ActorNoticeKind::ComponentAdded:
        return "added";
    case ActorNoticeKind::ComponentRemoving:
        return "removing";
    case ActorNoticeKind::ReplicationChanged:
        return "replication";
    case ActorNoticeKind::ReplicationFilterRepeated:
        return "filter repeated";
    case ActorNoticeKind::ReplicationStopped:
        return "stopped";
    case ActorNoticeKind::SubobjectAdded:
        return "subobject added";
    case ActorNoticeKind::SubobjectRemoved:
        return "subobject removed";
    case ActorNoticeKind::ComponentReplicationChanged:
        return "component replication";
    case ActorNoticeKind::AttachmentChanged:
        return "attachment";
    case ActorNoticeKind::LabelChanged:
        return "label";
    }

    return "?";
}

void ObserverHear(void*, World&, const ActorNotice& notice) noexcept {
    ObserverRecord(ObserverText(notice.kind), notice.actor, notice.object);
}

struct ObserverWorld {
    explicit ObserverWorld(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        if (registered) {
            auto component = RegisterNativeClass<ObserverComponent>(types);
            auto actor = RegisterNativeClass<ObserverActor>(types);
            registered = component.IsOk() && actor.IsOk();
            if (registered) {
                tokens[0] = component.Value();
                tokens[1] = actor.Value();
            }
        }

        WorldDesc desc;
        desc.name = "ActorObserver";
        desc.context = {0x4f42534552564552ull, 1};
        desc.timeStep = {ObserverStep, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        ObserverActor::ready = true;
        ObserverComponent::awakeAction = ObserverComponent::AwakeAction::Nothing;
        observerEventCount = 0;
    }

    ~ObserverWorld() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(tokens[1]).IsOk());
            CHECK(types.Unregister(tokens[0]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // Component 하나를 가진 Actor다.
    ObjectHandle Spawn(ObjectHandle* component = nullptr) noexcept {
        auto actor = world->SpawnActor<ObserverActor>();
        CHECK(actor);
        if (!actor) {
            return {};
        }

        if (component != nullptr) {
            auto added = world->AddComponent<ObserverComponent>(actor.Value());
            CHECK(added);
            *component = added ? added.Value() : ObjectHandle{};
        }

        observerEventCount = 0;
        return actor.Value();
    }

    void Frame() noexcept {
        CHECK(world->Tick(ObserverStep));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[2] = {};
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(WorldActorObserver_StartingComesBeforeOnStart) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));

    ObjectHandle component;
    const ObjectHandle actor = fixture.Spawn(&component);
    CHECK(!world.IsActorStartAnnounced(actor));
    // 시작 전에 더하고 뺀 Component는 알리지 않는다. Starting에서 처음부터 본다.
    CHECK(ObserverHeardNothing());

    fixture.Frame();
    CHECK(observerEvents[0].actor == actor && observerEvents[3].actor == actor);
    CHECK(ObserverEventsAre({"starting", "c.start", "a.start", "started"}));
    CHECK(world.IsActorStartAnnounced(actor));
    fixture.Frame();
    CHECK(ObserverHeardNothing());

    // 끝은 정리 hook보다 앞이고, 함께 없어지는 Component는 따로 알리지 않는다.
    REQUIRE(world.DestroyActor(actor));
    CHECK(ObserverHeardNothing());
    fixture.Frame();
    CHECK(ObserverEventsAre({"ending", "c.destroy", "a.destroy", "ended"}));
    CHECK(!world.IsActorStartAnnounced(actor));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// 꺼 둔 채 만든 Actor는 시작하지 않지만 관찰자는 안다. 켜져서 시작할 때 다시 알리지 않는다.
TEST(WorldActorObserver_DisabledActorsAreAnnouncedOnce) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));

    const auto disable = [&world](ObjectHandle actor, bool enabled) noexcept {
        auto set = world.With<Actor>(
            actor, [enabled](Actor& value) noexcept { return value.SetEnabled(enabled); });
        return set.IsOk();
    };
    const ObjectHandle woken = fixture.Spawn();
    const ObjectHandle asleep = fixture.Spawn();
    REQUIRE(disable(woken, false));
    REQUIRE(disable(asleep, false));
    fixture.Frame();
    CHECK(ObserverEventsAre({"starting", "starting"}));
    fixture.Frame();
    CHECK(ObserverHeardNothing());

    REQUIRE(disable(woken, true));
    fixture.Frame();
    CHECK(ObserverEventsAre({"a.start", "started"}));

    // 시작한 적이 없어도 Starting을 알렸으면 Ending을 알린다.
    REQUIRE(world.DestroyActor(asleep));
    fixture.Frame();
    CHECK(observerEvents[0].actor == asleep);
    CHECK(ObserverEventsAre({"ending", "a.destroy", "ended"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

TEST(WorldActorObserver_WaitsUntilTheActorIsReady) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));

    ObserverActor::ready = false;
    const ObjectHandle waiting = fixture.Spawn();
    const ObjectHandle dropped = fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverHeardNothing());

    // 알리기 전에 없어진 Actor는 끝도 알리지 않는다.
    REQUIRE(world.DestroyActor(dropped));
    fixture.Frame();
    CHECK(ObserverEventsAre({"a.destroy"}));

    ObserverActor::ready = true;
    fixture.Frame();
    CHECK(observerEvents[0].actor == waiting);
    CHECK(ObserverEventsAre({"starting", "a.start", "started"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

TEST(WorldActorObserver_AddedComponentsAreAnnouncedWhenFinished) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    const ObjectHandle actor = fixture.Spawn();
    fixture.Frame();
    observerEventCount = 0;

    auto added = world.AddComponent<ObserverComponent>(actor);
    REQUIRE(added);
    CHECK(observerEvents[1].actor == actor && observerEvents[1].component == added.Value());
    CHECK(ObserverEventsAre({"c.awake", "added"}));

    // 미뤄 더한 것은 끝낼 때다.
    auto deferred = world.AddComponentDeferred<ObserverComponent>(actor);
    REQUIRE(deferred);
    CHECK(ObserverHeardNothing());
    REQUIRE(world.FinishAddingComponent(deferred.Value()));
    CHECK(observerEvents[1].component == deferred.Value());
    CHECK(ObserverEventsAre({"c.awake", "added"}));
    fixture.Frame();
    CHECK(ObserverEventsAre({"c.start", "c.start"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// 더하다 만 Component는 ComponentAdded 없이 ComponentRemoving만 온다. 자기 Actor를 없앴으면 Actor의
// 끝 하나다.
TEST(WorldActorObserver_ComponentsThatDoNotSurviveAwakeAreNotAdded) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    const ObjectHandle actor = fixture.Spawn();
    fixture.Frame();
    observerEventCount = 0;

    ObserverComponent::awakeAction = ObserverComponent::AwakeAction::Fail;
    CHECK(!world.AddComponent<ObserverComponent>(actor));
    fixture.Frame();
    CHECK(ObserverEventsAre({"c.awake", "removing"}));

    ObserverComponent::awakeAction = ObserverComponent::AwakeAction::DestroySelf;
    (void)world.AddComponent<ObserverComponent>(actor);
    fixture.Frame();
    CHECK(ObserverEventsAre({"c.awake", "removing", "c.destroy"}));

    ObserverComponent::awakeAction = ObserverComponent::AwakeAction::DestroyOwner;
    (void)world.AddComponent<ObserverComponent>(actor);
    fixture.Frame();
    CHECK(ObserverEventsAre({"c.awake", "ending", "c.destroy", "a.destroy", "ended"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// World API로 없앤 것과 저장소에서 바로 파괴한 것이 같은 알림을 낸다.
TEST(WorldActorObserver_EveryComponentRemovalIsAnnounced) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    ObjectHandle first;
    const ObjectHandle actor = fixture.Spawn(&first);
    auto second = world.AddComponent<ObserverComponent>(actor);
    REQUIRE(second);
    fixture.Frame();
    observerEventCount = 0;

    REQUIRE(world.DestroyComponent(first));
    CHECK(ObserverHeardNothing());
    fixture.Frame();
    CHECK(observerEvents[0].actor == actor && observerEvents[0].component == first);
    CHECK(ObserverEventsAre({"removing", "c.destroy"}));

    REQUIRE(world.Objects().RequestDestroy(world.Access(), second.Value()));
    fixture.Frame();
    fixture.Frame();
    REQUIRE(observerEventCount == 1);
    CHECK(observerEvents[0].actor == actor && observerEvents[0].component == second.Value());
    CHECK(ObserverEventsAre({"removing"}));

    // Actor를 저장소에서 바로 파괴해도 끝을 한 번 알린다.
    REQUIRE(world.Objects().RequestDestroy(world.Access(), actor));
    fixture.Frame();
    fixture.Frame();
    CHECK(observerEvents[0].actor == actor);
    CHECK(ObserverEventsAre({"ending", "ended"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// Component를 없앤 뒤 같은 정리에서 Actor도 없어지면 Actor의 끝 하나로 알린다.
TEST(WorldActorObserver_RemovalWithItsActorIsOneEnding) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    ObjectHandle component;
    const ObjectHandle actor = fixture.Spawn(&component);
    fixture.Frame();
    observerEventCount = 0;

    REQUIRE(world.DestroyComponent(component));
    REQUIRE(world.DestroyActor(actor));
    fixture.Frame();
    CHECK(ObserverEventsAre({"ending", "c.destroy", "a.destroy", "ended"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

namespace {

// 알림을 받는 동안 관찰자 목록을 고치는 관찰자다.
struct ObserverSwitch {
    const char* name = "";
    ObserverSwitch* add = nullptr;
    ObserverSwitch* remove = nullptr;

    static void Hear(void* context, World& world, const ActorNotice& notice) noexcept {
        if (notice.kind != ActorNoticeKind::Starting) {
            return;
        }

        auto& self = *static_cast<ObserverSwitch*>(context);
        ObserverRecord(self.name);
        if (ObserverSwitch* added = self.add) {
            self.add = nullptr;
            CHECK(world.AddActorObserver(&ObserverSwitch::Hear, added));
        }

        if (ObserverSwitch* removed = self.remove) {
            self.remove = nullptr;
            CHECK(world.RemoveActorObserver(&ObserverSwitch::Hear, removed));
            CHECK(world.RemoveActorObserver(&ObserverSwitch::Hear, removed).Error() ==
                  ErrorCode::NotFound);
        }
    }
};

} // namespace

TEST(WorldActorObserver_ListCanChangeDuringANotice) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    ObserverSwitch a{"a"};
    ObserverSwitch b{"b"};
    ObserverSwitch c{"c"};
    ObserverSwitch d{"d"};
    REQUIRE(world.AddActorObserver(&ObserverSwitch::Hear, &a));
    REQUIRE(world.AddActorObserver(&ObserverSwitch::Hear, &b));
    REQUIRE(world.AddActorObserver(&ObserverSwitch::Hear, &c));

    // a가 d를 더하고 c를 뺀다: 이번 알림에서 c는 차례가 오지 않고 d는 다음부터 듣는다.
    a.add = &d;
    a.remove = &c;
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"a", "b", "a.start"}));

    // b가 자기를 뺀다: 뒤의 d는 그대로 듣는다.
    b.remove = &b;
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"a", "b", "d", "a.start"}));

    // 뺐다가 같은 알림에서 다시 더한 것은 다음 알림부터 듣는다.
    a.remove = &d;
    a.add = nullptr;
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"a", "a.start"}));
    REQUIRE(world.AddActorObserver(&ObserverSwitch::Hear, &d));
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"a", "d", "a.start"}));

    REQUIRE(world.RemoveActorObserver(&ObserverSwitch::Hear, &a));
    REQUIRE(world.RemoveActorObserver(&ObserverSwitch::Hear, &d));
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"a.start"}));
}

TEST(WorldActorObserver_RejectsWrongRegistrations) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    int32 other = 0;
    CHECK(world.AddActorObserver(nullptr, &other).Error() == ErrorCode::InvalidArgument);
    CHECK(world.RemoveActorObserver(&ObserverHear, nullptr).Error() == ErrorCode::NotFound);
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    CHECK(world.AddActorObserver(&ObserverHear, nullptr).Error() == ErrorCode::AlreadyExists);
    // context가 다르면 다른 관찰자다.
    REQUIRE(world.AddActorObserver(&ObserverHear, &other));
    REQUIRE(world.BeginPlay());
    (void)fixture.Spawn();
    fixture.Frame();
    CHECK(ObserverEventsAre({"starting", "starting", "a.start", "started", "started"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, &other));
}

// 루트의 부모가 바뀔 때만 알린다: 붙이기, 부모 바꾸기, 떼기, 부모가 없어짐. 루트가 아닌 Component의
// 붙이기와 같은 부모에 다시 붙이기는 알리지 않는다.
TEST(WorldActorObserver_RootAttachmentIsAnnounced) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    ObjectHandle actors[3];
    ObjectHandle roots[3];
    for (usize index = 0; index < 3; ++index) {
        auto actor = world.SpawnActor<ObserverActor>();
        REQUIRE(actor);
        auto root = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(root);
        REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        }));
        actors[index] = actor.Value();
        roots[index] = root.Value();
    }

    auto part = world.AddComponent<SceneComponent>(actors[0]);
    REQUIRE(part);
    fixture.Frame();
    observerEventCount = 0;
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    const auto attach = [&](ObjectHandle child, ObjectHandle parent) noexcept {
        return world.With<SceneComponent>(
            child, [parent](SceneComponent& value) noexcept { return value.AttachTo(parent); });
    };
    REQUIRE(attach(part.Value(), roots[0]));
    CHECK(ObserverHeardNothing());

    REQUIRE(attach(roots[1], roots[0]));
    CHECK(observerEvents[0].actor == actors[1]);
    CHECK(ObserverEventsAre({"attachment"}));
    REQUIRE(attach(roots[1], roots[0]));
    CHECK(ObserverHeardNothing());

    // 다른 부모로 옮기면 한 번이다.
    REQUIRE(attach(roots[1], roots[2]));
    CHECK(ObserverEventsAre({"attachment"}));
    REQUIRE(world.With<SceneComponent>(
        roots[1], [](SceneComponent& value) noexcept { return value.Detach(); }));
    CHECK(ObserverEventsAre({"attachment"}));

    // 부모가 없어지면 떨어진 쪽만 알린다. 끝나는 Actor는 Ending 하나다.
    REQUIRE(attach(roots[1], roots[2]));
    observerEventCount = 0;
    REQUIRE(world.DestroyActor(actors[2]));
    fixture.Frame();
    usize attachments = 0;
    for (usize index = 0; index < observerEventCount; ++index) {
        if (strcmp(observerEvents[index].text, "attachment") == 0) {
            ++attachments;
            CHECK(observerEvents[index].actor == actors[1]);
        }
    }

    CHECK(attachments == 1);
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// 루트를 바꿔 부모가 달라지면 붙이기와 같이 알리고, 같으면 알리지 않는다.
TEST(WorldActorObserver_NewRootCanChangeTheParent) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    ObjectHandle actors[2];
    ObjectHandle roots[2];
    const auto setRoot = [&world](ObjectHandle actor, ObjectHandle root) noexcept {
        return world.With<Actor>(
            actor, [root](Actor& value) noexcept { return value.SetRootComponent(root); });
    };
    for (usize index = 0; index < 2; ++index) {
        auto actor = world.SpawnActor<ObserverActor>();
        REQUIRE(actor);
        auto root = world.AddComponent<SceneComponent>(actor.Value());
        REQUIRE(root);
        REQUIRE(setRoot(actor.Value(), root.Value()));
        actors[index] = actor.Value();
        roots[index] = root.Value();
    }

    auto loose = world.AddComponent<SceneComponent>(actors[1]);
    auto other = world.AddComponent<SceneComponent>(actors[1]);
    REQUIRE(loose && other);
    REQUIRE(world.With<SceneComponent>(
        roots[1], [&](SceneComponent& value) noexcept { return value.AttachTo(roots[0]); }));
    fixture.Frame();
    observerEventCount = 0;
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    REQUIRE(setRoot(actors[1], loose.Value()));
    CHECK(observerEvents[0].actor == actors[1]);
    CHECK(ObserverEventsAre({"attachment"}));
    REQUIRE(setRoot(actors[1], other.Value()));
    CHECK(ObserverHeardNothing());
    REQUIRE(setRoot(actors[1], roots[1]));
    CHECK(ObserverEventsAre({"attachment"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

#if ROCKS_WITH_EDITOR_DATA
// 게임이 바꾼 편집 이름도 알린다. 같은 이름이면 알리지 않는다.
TEST(WorldActorObserver_LabelChangesAreAnnounced) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    auto actor = world.SpawnActor<ObserverActor>();
    REQUIRE(actor);
    fixture.Frame();
    observerEventCount = 0;
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    const auto label = [&](StringView name) noexcept {
        return world.With<Actor>(actor.Value(),
                                 [name](Actor& value) noexcept { return value.SetLabel(name); });
    };
    REQUIRE(label("Door"));
    CHECK(observerEvents[0].actor == actor.Value());
    CHECK(ObserverEventsAre({"label"}));
    REQUIRE(label("Door"));
    CHECK(ObserverHeardNothing());
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}
#endif

// 늦게 더한 관찰자도 앞서 시작한 Actor의 나머지 알림을 받는다.
TEST(WorldActorObserver_LateObserversHearTheRest) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    ObjectHandle component;
    const ObjectHandle actor = fixture.Spawn(&component);
    fixture.Frame();
    CHECK(world.IsActorStartAnnounced(actor));
    CHECK(!world.IsActorStartAnnounced(component));
    CHECK(!world.IsActorStartAnnounced(ObjectHandle{}));
    observerEventCount = 0;

    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    REQUIRE(world.DestroyComponent(component));
    fixture.Frame();
    CHECK(ObserverEventsAre({"removing", "c.destroy"}));
    REQUIRE(world.DestroyActor(actor));
    fixture.Frame();
    CHECK(ObserverEventsAre({"ending", "a.destroy", "ended"}));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

TEST(WorldActorObserver_WorldEndAnnouncesEveryActorOnce) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    fixture.Frame();
    // 아직 시작하지 않은 Actor는 끝도 알리지 않는다.
    const ObjectHandle waiting = fixture.Spawn();

    REQUIRE(world.EndPlay(EndPlayReason::Quit));
    auto count = [](ObjectHandle actor, const char* text) noexcept {
        usize found = 0;
        for (usize index = 0; index < observerEventCount; ++index) {
            const ObserverEvent& event = observerEvents[index];
            found += event.actor == actor && strcmp(event.text, text) == 0 ? 1 : 0;
        }

        return found;
    };
    // World가 스스로 만든 WorldSettings의 끝도 오므로 만든 것만 센다.
    for (const char* text : {"ending", "ended"}) {
        CHECK(count(first, text) == 1 && count(second, text) == 1 && count(waiting, text) == 0);
    }

    observerEventCount = 0;
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// Ended까지 Actor와 component를 읽을 수 있다. 그 사이에 바뀐 것은 알리지 않는다.
TEST(WorldActorObserver_EndedActorsCanStillBeRead) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    const ObjectHandle actor = fixture.Spawn();
    auto component = world.AddComponent<ObserverComponent>(actor);
    REQUIRE(component);
    fixture.Frame();
    struct Seen {
        ObjectHandle actor;
        ObjectHandle component;
        uint32 calls = 0;
        bool readable = true;
    } seen{.actor = actor, .component = component.Value()};
    const auto look = [](void* context, World& where, const ActorNotice& notice) noexcept {
        auto& self = *static_cast<Seen*>(context);
        const bool ends =
            notice.kind == ActorNoticeKind::Ending || notice.kind == ActorNoticeKind::Ended;
        if (notice.actor != self.actor || !ends) {
            return;
        }

        ++self.calls;
        const auto owner = where.With<Component>(
            self.component, [](Component& value) noexcept { return value.GetOwner(); });
        const auto lists = where.With<Actor>(
            self.actor, [](Actor& value) noexcept { return value.Components().Size() == 1; });
        self.readable = self.readable && where.HasActor(self.actor) && owner &&
                        owner.Value() == self.actor && lists && lists.Value();
        // 이미 없애는 중이므로 다시 시켜도 되풀이하지 않는다.
        (void)where.DestroyActor(self.actor);
    };
    REQUIRE(world.AddActorObserver(look, &seen));
    REQUIRE(world.DestroyActor(actor));
    fixture.Frame();
    fixture.Frame();
    CHECK((seen.calls == 2 && seen.readable && !world.HasActor(actor)));
    observerEventCount = 0;
    REQUIRE(world.RemoveActorObserver(look, &seen));
}

// Level을 내리면 그 Actor의 끝을 하나씩 알린다. 다른 Level의 Actor는 알리지 않는다.
TEST(WorldActorObserver_LevelUnloadAnnouncesItsActors) {
    ObserverWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.BeginPlay());
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    auto level = world.CreateLevel("Cell");
    REQUIRE(level);
    SpawnParams inside;
    inside.level = level.Value();
    auto actor = world.SpawnActor<ObserverActor>(inside);
    REQUIRE(actor);
    REQUIRE(world.AddComponent<ObserverComponent>(actor.Value()));
    fixture.Spawn();
    fixture.Frame();
    observerEventCount = 0;
    REQUIRE(world.DestroyLevel(level.Value()));
    fixture.Frame();
    CHECK(observerEvents[0].actor == actor.Value());
    CHECK(ObserverEventsAre({"ending", "c.destroy", "a.destroy", "ended"}));
    CHECK(!world.HasLevel(level.Value()));
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

// 편집 World의 Actor는 시작하지 않는다.
TEST(WorldActorObserver_EditorWorldsAnnounceNothing) {
    ObserverWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    REQUIRE(world.AddActorObserver(&ObserverHear, nullptr));
    ObjectHandle component;
    const ObjectHandle actor = fixture.Spawn(&component);
    fixture.Frame();
    REQUIRE(world.DestroyComponent(component));
    fixture.Frame();
    REQUIRE(world.DestroyActor(actor));
    fixture.Frame();
    CHECK(ObserverHeardNothing());
    REQUIRE(world.RemoveActorObserver(&ObserverHear, nullptr));
}

} // namespace rocks::test::world_actor_observer_tests_file
