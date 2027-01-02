#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <math.h>

// 자식 Actor 컴포넌트(Docs/Design/EngineRuntime 47장 CHA1)의 시험이다: 만들고 붙이기, 없애기, 시작
// 순서, 숨김, 고리와 깊이, 자식의 hook이 낸 파괴, 재생성, 편집 World, 할당 실패.
using namespace rocks;
namespace world_child_actor_tests_file {
namespace {

constexpr double Tolerance = 1.0e-6;
constexpr uint32 MaxEvents = 16;

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return fabs(value.x - expected.x) <= Tolerance && fabs(value.y - expected.y) <= Tolerance &&
           fabs(value.z - expected.z) <= Tolerance;
}

enum class ChildEvent : uint8 {
    PartAwake,
    PartStart,
    PartDestroy,
    TankStart,
    TankDestroy,
};

// 자식의 OnAwake가 할 일이다.
enum class AwakeAction : uint8 {
    None,
    DestroySelf,
    DestroyParent,
    Fail,
};

// hook 기록이다. hook은 인자를 받지 않으므로 파일에 두고 Fixture가 비운다.
struct ChildLog {
    void Add(ChildEvent event) noexcept {
        if (count < MaxEvents) {
            events[count++] = event;
        }
    }

    uint32 CountOf(ChildEvent event) const noexcept {
        uint32 found = 0;
        for (uint32 index = 0; index < count; ++index) {
            found += events[index] == event ? 1 : 0;
        }

        return found;
    }

    ChildEvent events[MaxEvents] = {};
    uint32 count = 0;
    AwakeAction action = AwakeAction::None;
    // PartActor가 OnAwake에서 본 부모다.
    ObjectHandle parentAtAwake;
    // PartScene이 등록될 때 본 자기 자리다.
    Vec3d registeredAt;
    // PartScene이 받은 보이기 알림 수다.
    uint32 visibilityChanges = 0;
    EndPlayReason destroyReason = EndPlayReason::Destroyed;
    bool partReady = true;
};

ChildLog g_log;

class TankActor : public Actor {
    ROCKS_NATIVE_TYPE(TankActor, Actor, 0x3c5f7e10a94b4d21ull, 0x8e2d6b01f7c35a94ull)

public:
    explicit TankActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    void OnStart() noexcept override {
        g_log.Add(ChildEvent::TankStart);
    }

    void OnDestroy(EndPlayReason) noexcept override {
        g_log.Add(ChildEvent::TankDestroy);
    }
};

class PartActor : public Actor {
    ROCKS_NATIVE_TYPE(PartActor, Actor, 0x7a1e90c4d85f4b36ull, 0xb40c8fe2356d17a9ull)

public:
    explicit PartActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    bool IsReadyToStart() const noexcept override {
        return g_log.partReady;
    }

    Result<void> OnAwake() noexcept override {
        g_log.Add(ChildEvent::PartAwake);
        g_log.parentAtAwake = ParentActor();
        switch (g_log.action) {
        case AwakeAction::None:
            break;
        case AwakeAction::DestroySelf:
            return Destroy();
        case AwakeAction::DestroyParent:
            return GetWorld().DestroyActor(ParentActor());
        case AwakeAction::Fail:
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return Result<void>::Success();
    }

    void OnStart() noexcept override {
        g_log.Add(ChildEvent::PartStart);
    }

    void OnDestroy(EndPlayReason reason) noexcept override {
        g_log.Add(ChildEvent::PartDestroy);
        g_log.destroyReason = reason;
    }
};

class OtherPart final : public PartActor {
    ROCKS_NATIVE_TYPE(OtherPart, PartActor, 0x19d4b7fa602c4e85ull, 0xa57e03c9d4812bf6ull)

public:
    explicit OtherPart(Allocator& allocator) noexcept : PartActor(allocator) {
    }
};

class ReplicatedPart final : public PartActor {
    ROCKS_NATIVE_TYPE(ReplicatedPart, PartActor, 0x2f80d6c3b91e4a57ull, 0x8c64f1a20be973d5ull)

public:
    explicit ReplicatedPart(Allocator& allocator) noexcept : PartActor(allocator) {
        PrimaryReplication().enabled = true;
    }
};

// 등록될 때의 자리를 적고 보이기 알림을 센다.
class PartScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(PartScene, SceneComponent, 0x5ef2083bc7614da9ull, 0x93b6d15e70fa248cull)

public:
    explicit PartScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

protected:
    Result<void> OnRegister() noexcept override {
        g_log.registeredAt = WorldLocation();
        return SceneComponent::OnRegister();
    }

    void OnVisibilityChanged() noexcept override {
        SceneComponent::OnVisibilityChanged();
        ++g_log.visibilityChanges;
    }
};

// 자기 자식으로 Number - 1을 두는 클래스다. 클래스가 모두 달라 깊이 한도만 끝낼 수 있다.
constexpr uint32 ChainLength = ChildActorComponent::MaxChildActorDepth + 2;
uint32 g_chainMade = 0;

constexpr TypeId ChainType(uint32 number) noexcept {
    return TypeId{0x64c0f19e3ab84d72ull, 0xd1750000ull + number};
}

template <uint32 Number>
class ChainActor final : public Actor {
    ROCKS_NATIVE_TYPE(ChainActor, Actor, 0x64c0f19e3ab84d72ull, 0xd1750000ull + Number)

public:
    explicit ChainActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    Result<void> OnAwake() noexcept override {
        ++g_chainMade;
        World& world = GetWorld();
        auto mount = world.AddComponent<ChildActorComponent>(Handle());
        if (!mount) {
            return Result<void>::Failure(mount.Error());
        }

        if constexpr (Number != 0) {
            (void)world.With<ChildActorComponent>(
                mount.Value(), [](ChildActorComponent& value) noexcept {
                    return value.SetChildActorClass(ClassRef<Actor>(ChainType(Number - 1)));
                });
        }

        return Result<void>::Success();
    }
};

struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Game, bool playing = true,
                     bool withChain = false) noexcept
        : failing(system), types(failing), modules(types, failing) {
        g_log = ChildLog{};
        g_chainMade = 0;
        bool ready = RegisterWorldTypes(modules).IsOk() && Register<TankActor>() &&
                     Register<PartActor>() && Register<OtherPart>() && Register<ReplicatedPart>() &&
                     Register<PartScene>() && (!withChain || RegisterChain<ChainLength>());
        WorldDesc desc;
        desc.name = "Test";
        desc.kind = kind;
        desc.context = {0x43484131ull, 1};
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        ready = ready && created;
        if (ready) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() &&
                    (!playing || kind == WorldKind::Editor || world->BeginPlay().IsOk());
        }

        valid = ready;
    }

    ~Fixture() {
        failing.DisableFailure();
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        while (tokenCount != 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    template <uint32 Count>
    bool RegisterChain() noexcept {
        if constexpr (Count == 0) {
            return true;
        } else {
            return Register<ChainActor<Count - 1>>() && RegisterChain<Count - 1>();
        }
    }

    // place에 둔 루트와 자식 컴포넌트를 가진 탱크다. 끝내지 않은 채 돌려준다.
    struct Tank {
        ObjectHandle actor;
        ObjectHandle root;
        ObjectHandle mount;
    };

    Tank Prepare(TypeId childClass, const Transform& place = Transform::Identity(),
                 const Transform& mountPlace = Transform::Identity()) noexcept {
        Tank tank;
        auto actor = world->SpawnActorDeferred<TankActor>();
        if (!actor) {
            return tank;
        }

        tank.actor = actor.Value();
        auto root = world->AddComponent<SceneComponent>(tank.actor);
        auto mount = world->AddComponent<ChildActorComponent>(tank.actor);
        if (!root || !mount) {
            return tank;
        }

        tank.root = root.Value();
        tank.mount = mount.Value();
        CHECK(world->With<Actor>(tank.actor, [&tank](Actor& value) noexcept {
            return value.SetRootComponent(tank.root);
        }));
        CHECK(world->With<SceneComponent>(tank.root, [&place](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(place);
        }));
        CHECK(world->With<ChildActorComponent>(
            tank.mount, [&](ChildActorComponent& value) noexcept -> Result<void> {
                if (auto attached = value.AttachTo(tank.root); !attached) {
                    return attached;
                }

                if (auto placed = value.SetRelativeTransform(mountPlace); !placed) {
                    return placed;
                }

                return value.SetChildActorClass(ClassRef<Actor>(childClass));
            }));
        return tank;
    }

    Tank Make(TypeId childClass, const Transform& place = Transform::Identity(),
              const Transform& mountPlace = Transform::Identity()) noexcept {
        Tank tank = Prepare(childClass, place, mountPlace);
        CHECK(world->FinishSpawning(tank.actor));
        return tank;
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    template <class T>
    bool Enable(ObjectHandle object, bool enabled) noexcept {
        return world
            ->With<T>(object, [enabled](T& value) noexcept { return value.SetEnabled(enabled); })
            .IsOk();
    }

    bool IsShown(ObjectHandle scene) noexcept {
        auto shown = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.IsVisible(); });
        return shown && shown.Value();
    }

    // 살아 있는 Actor 가운데 PartActor다.
    uint32 PartCount() noexcept {
        uint32 parts = 0;
        (void)world->With<Level>(world->PersistentLevel(), [&](Level& level) noexcept {
            for (const ObjectHandle actor : level.SpawnedActors()) {
                auto part = world->With<PartActor>(actor, [](PartActor&) noexcept {});
                parts += part && !world->IsPendingDestroy(actor) ? 1 : 0;
            }
        });
        return parts;
    }

    bool Tick() noexcept {
        return world->Tick(1.0 / 60.0).IsOk();
    }

    static constexpr uint32 MaxTokens = 5 + ChainLength;
    SystemAllocator system;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    UniquePtr<World> world;
    bool valid = false;
};

Transform At(double x, double y, double z, double scale = 1.0) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::Splat(scale));
}

} // namespace

// 등록이 끝나면 자식을 만들어 붙인다. 자식은 깨어날 때 부모를 알고, 저장하지 않는 Actor다.
TEST(WorldChildActor_MadeWhenTheComponentRegisters) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank =
        fixture.Make(PartActor::StaticTypeId, At(100.0, 0.0, 0.0, 2.0), At(0.0, 10.0, 0.0));
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    CHECK(g_log.parentAtAwake == tank.actor);
    CHECK(world.IsTransientActor(child));
    auto asked = world.With<Actor>(child, [&tank](Actor& value) noexcept {
        return value.IsChildActor() && value.ParentActor() == tank.actor &&
               value.ParentComponent() == tank.mount && value.Owner().IsNull();
    });
    CHECK(asked && asked.Value());

    // 루트가 없던 클래스라 하나 만들었다. 컴포넌트의 자리에 있고 scale을 따른다.
    const ObjectHandle root = fixture.RootOf(child);
    REQUIRE(!root.IsNull());
    CHECK(fixture.ParentOf(root) == tank.mount);
    auto place = world.With<SceneComponent>(
        root, [](SceneComponent& value) noexcept { return value.WorldTransformOrComponents(); });
    REQUIRE(place);
    CHECK(NearVector(place.Value().translation, Vec3d(100.0, 20.0, 0.0)));
    auto scale = world.With<SceneComponent>(
        root, [](SceneComponent& value) noexcept { return value.WorldScale3D(); });
    REQUIRE(scale);
    CHECK(NearVector(scale.Value(), Vec3d::Splat(2.0)));

    Array<ObjectHandle> children(fixture.system);
    REQUIRE(world.CollectChildActors(tank.actor, true, children));
    REQUIRE(children.Size() == 1);
    CHECK(children[0] == child);
    auto parentAsked =
        world.With<Actor>(tank.actor, [](Actor& value) noexcept { return value.IsChildActor(); });
    CHECK(parentAsked && !parentAsked.Value());
}

// 값을 넣는 콜백은 등록보다 먼저 돈다. 콜백이 만든 루트는 처음부터 컴포넌트 자리에서 등록되고,
// 자식의 월드 scale이 지켜진다.
TEST(WorldChildActor_ConfiguresBeforeRegistering) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(TypeId{}, At(100.0, 0.0, 0.0, 2.0));
    CHECK(world.ChildActorOf(tank.mount).IsNull());
    REQUIRE(world.With<ChildActorComponent>(tank.mount, [](ChildActorComponent& value) noexcept {
        value.setsChildOwner = true;
        return value.SetChildActorClass(ClassRef<Actor>(PartActor::StaticTypeId));
    }));

    uint32 announced = 0;
    REQUIRE(world.With<ChildActorComponent>(
        tank.mount, [&announced](ChildActorComponent& value) noexcept -> Result<void> {
            auto added = value.childActorCreated.TryAddLambda(
                [&announced](WeakObjectRef<Actor>) noexcept { ++announced; });
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        }));
    const ChildActorConfigure configure{
        +[](void*, World& owner, ObjectHandle child) noexcept {
            auto root = owner.AddComponent<PartScene>(child);
            REQUIRE(root);
            CHECK(owner.With<SceneComponent>(root.Value(), [](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(At(0.0, 0.0, 0.0, 3.0));
            }));
            CHECK(owner.With<Actor>(child, [&root](Actor& value) noexcept {
                return value.SetRootComponent(root.Value());
            }));
        },
        nullptr};
    auto made = world.With<ChildActorComponent>(tank.mount,
                                                [&configure](ChildActorComponent& value) noexcept {
                                                    return value.CreateChildActor(configure);
                                                });
    REQUIRE(made);
    CHECK(announced == 1);
    CHECK(NearVector(g_log.registeredAt, Vec3d(100.0, 0.0, 0.0)));
    auto scale = world.With<SceneComponent>(
        fixture.RootOf(made.Value()),
        [](SceneComponent& value) noexcept { return value.WorldScale3D(); });
    REQUIRE(scale);
    CHECK(NearVector(scale.Value(), Vec3d::Splat(6.0)));
    auto owner =
        world.With<Actor>(made.Value(), [](Actor& value) noexcept { return value.Owner(); });
    CHECK(owner && owner.Value() == tank.actor);
}

// 부모 scale이 0이면 월드 scale을 되돌릴 수 없어 클래스 루트의 상대 scale을 쓴다.
TEST(WorldChildActor_KeepsTheClassScaleUnderZeroScale) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const auto tank = fixture.Make(PartActor::StaticTypeId, At(5.0, 0.0, 0.0, 0.0));
    const ObjectHandle child = fixture.world->ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    auto scale = fixture.world->With<SceneComponent>(
        fixture.RootOf(child),
        [](SceneComponent& value) noexcept { return value.RelativeTransform().scale; });
    REQUIRE(scale);
    CHECK(NearVector(scale.Value(), Vec3d::One()));
}

// Static 컴포넌트에도 깨어난 Movable 자식이 붙고, Movable 컴포넌트에도 Static 자식이 붙는다.
TEST(WorldChildActor_AttachesAcrossMobility) {
    for (const bool staticParent : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const auto tank = fixture.Prepare(TypeId{});
        if (staticParent) {
            for (const ObjectHandle scene : {tank.root, tank.mount}) {
                REQUIRE(world.With<SceneComponent>(scene, [](SceneComponent& value) noexcept {
                    value.SetMobility(ComponentMobility::Static);
                }));
            }
        }

        REQUIRE(world.FinishSpawning(tank.actor));
        REQUIRE(
            world.With<ChildActorComponent>(tank.mount, [](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(PartActor::StaticTypeId));
            }));
        const ChildActorConfigure configure{
            +[](void* user, World& owner, ObjectHandle child) noexcept {
                auto root = owner.AddComponent<PartScene>(child);
                REQUIRE(root);
                const bool movable = *static_cast<const bool*>(user);
                CHECK(owner.With<SceneComponent>(
                    root.Value(), [movable](SceneComponent& value) noexcept {
                        value.SetMobility(movable ? ComponentMobility::Movable
                                                  : ComponentMobility::Static);
                    }));
                CHECK(owner.With<Actor>(child, [&root](Actor& value) noexcept {
                    return value.SetRootComponent(root.Value());
                }));
            },
            const_cast<bool*>(&staticParent)};
        auto made = world.With<ChildActorComponent>(
            tank.mount, [&configure](ChildActorComponent& value) noexcept {
                return value.CreateChildActor(configure);
            });
        REQUIRE(made);
        CHECK(fixture.ParentOf(fixture.RootOf(made.Value())) == tank.mount);
    }
}

// 부모를 없애면 자식도 같은 프레임에 먼저 끝난다.
TEST(WorldChildActor_EndsWithItsParent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    REQUIRE(fixture.Tick());
    g_log.count = 0;

    REQUIRE(world.DestroyActor(tank.actor));
    CHECK(world.IsPendingDestroy(child));
    CHECK(world.ChildActorOf(tank.mount).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(g_log.count == 2);
    CHECK(g_log.events[0] == ChildEvent::PartDestroy);
    CHECK(g_log.events[1] == ChildEvent::TankDestroy);
    CHECK(g_log.destroyReason == EndPlayReason::Destroyed);
    CHECK(!world.HasActor(child));
}

// 컴포넌트만 없애도 그 자식이 끝난다. 부모 Actor는 남는다.
TEST(WorldChildActor_EndsWithItsComponent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    REQUIRE(world.DestroyComponent(tank.mount));
    CHECK(world.IsPendingDestroy(child));
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(child));
    CHECK(world.HasActor(tank.actor));
}

// 게임이 자식을 없애면 참조만 비고 저절로 다시 생기지 않는다. 부르면 다시 만든다.
TEST(WorldChildActor_StaysGoneWhenTheGameDestroysIt) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    REQUIRE(world.DestroyActor(world.ChildActorOf(tank.mount)));
    CHECK(world.ChildActorOf(tank.mount).IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.PartCount() == 0);
    CHECK(world.HasActor(tank.actor));
    auto made = world.With<ChildActorComponent>(
        tank.mount, [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); });
    REQUIRE(made);
    CHECK(world.ChildActorOf(tank.mount) == made.Value());
    CHECK(fixture.PartCount() == 1);
}

// 클래스를 바꾸면 옛 자식에 붙어 있던 남의 Actor가 새 자식으로 옮겨 간다.
TEST(WorldChildActor_ChangingTheClassMovesGuests) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId, At(100.0, 0.0, 0.0));
    const ObjectHandle first = world.ChildActorOf(tank.mount);
    const auto guest = fixture.Make(TypeId{}, At(0.0, 7.0, 0.0));
    REQUIRE(world.With<SceneComponent>(
        guest.root, [root = fixture.RootOf(first)](SceneComponent& value) noexcept {
            return value.AttachTo(root);
        }));
    const auto change = [&](TypeId type) noexcept {
        return world.With<ChildActorComponent>(
            tank.mount, [type](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(type));
            });
    };
    REQUIRE(change(OtherPart::StaticTypeId));
    const ObjectHandle second = world.ChildActorOf(tank.mount);
    REQUIRE(!second.IsNull() && second != first);
    CHECK(world.IsPendingDestroy(first));
    CHECK(fixture.ParentOf(guest.root) == fixture.RootOf(second));
    REQUIRE(fixture.Tick());
    CHECK(fixture.PartCount() == 1);
    auto place = world.With<SceneComponent>(
        guest.root, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
    REQUIRE(place);
    CHECK(NearVector(place.Value(), Vec3d(100.0, 7.0, 0.0)));

    // 같은 클래스는 그대로 두고, null은 자식만 없앤다.
    REQUIRE(change(OtherPart::StaticTypeId));
    CHECK(world.ChildActorOf(tank.mount) == second);
    REQUIRE(change(TypeId{}));
    CHECK(world.ChildActorOf(tank.mount).IsNull());
    REQUIRE(fixture.Tick());
    CHECK(fixture.PartCount() == 0);
    CHECK(world.HasActor(guest.actor));
}

// 조상과 같은 클래스는 만들지 않는다. 부모는 자식 없이 산다.
TEST(WorldChildActor_RefusesItsOwnClass) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const auto tank = fixture.Make(TankActor::StaticTypeId);
    CHECK(fixture.world->HasActor(tank.actor));
    CHECK(fixture.world->ChildActorOf(tank.mount).IsNull());
    CHECK(fixture.world->DidComponentFail(tank.mount) == false);
}

// 클래스가 모두 다른 사슬은 깊이 한도에서 끝난다.
TEST(WorldChildActor_StopsAtTheDepthLimit) {
    Fixture fixture(WorldKind::Game, true, true);
    REQUIRE(fixture.valid);
    auto top = fixture.world->SpawnActor(ChainType(ChainLength - 1));
    REQUIRE(top);
    Array<ObjectHandle> children(fixture.system);
    REQUIRE(fixture.world->CollectChildActors(top.Value(), true, children));
    CHECK(children.Size() == ChildActorComponent::MaxChildActorDepth);
    CHECK(g_chainMade == ChildActorComponent::MaxChildActorDepth + 1);
    REQUIRE(fixture.world->DestroyActor(top.Value()));
    for (const ObjectHandle child : children) {
        CHECK(fixture.world->IsPendingDestroy(child));
    }

    REQUIRE(fixture.Tick());
}

// 자식의 OnAwake가 자신을 없애거나 실패하면 부모는 자식 없이 산다. 부모를 없애면 둘 다 끝난다.
TEST(WorldChildActor_SurvivesHooksThatDestroy) {
    for (const AwakeAction action :
         {AwakeAction::DestroySelf, AwakeAction::Fail, AwakeAction::DestroyParent}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        g_log.action = action;
        const auto tank = fixture.Prepare(PartActor::StaticTypeId);
        const auto finished = world.FinishSpawning(tank.actor);
        CHECK(finished.IsOk() == (action != AwakeAction::DestroyParent));
        CHECK(world.ChildActorOf(tank.mount).IsNull());
        CHECK(fixture.PartCount() == 0);
        REQUIRE(fixture.Tick());
        CHECK(world.HasActor(tank.actor) == (action != AwakeAction::DestroyParent));
        CHECK(g_log.CountOf(ChildEvent::PartAwake) == 1);
    }
}

// 자식의 OnStart가 부모 Actor의 것보다 먼저 온다. 한 번씩만 온다.
TEST(WorldChildActor_StartsInsideItsParent) {
    Fixture fixture(WorldKind::Game, false);
    REQUIRE(fixture.valid);
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    REQUIRE(!fixture.world->ChildActorOf(tank.mount).IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(g_log.count == 3);
    CHECK(g_log.events[0] == ChildEvent::PartAwake);
    CHECK(g_log.events[1] == ChildEvent::PartStart);
    CHECK(g_log.events[2] == ChildEvent::TankStart);
}

// 꺼진 부모의 자식은 시작하지 않고, 부모를 켜면 함께 시작한다.
TEST(WorldChildActor_WaitsForADisabledParent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Prepare(PartActor::StaticTypeId);
    REQUIRE(fixture.Enable<Actor>(tank.actor, false));
    REQUIRE(world.FinishSpawning(tank.actor));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(g_log.CountOf(ChildEvent::PartStart) == 0);
    REQUIRE(fixture.Enable<Actor>(tank.actor, true));
    REQUIRE(fixture.Tick());
    CHECK(g_log.CountOf(ChildEvent::PartStart) == 1);
    CHECK(g_log.CountOf(ChildEvent::TankStart) == 1);
}

// 꺼진 자식이나 준비되지 않은 자식은 부모를 막지 않고, 될 때 시작한다.
TEST(WorldChildActor_LateChildrenDoNotBlockTheParent) {
    for (const bool disabled : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        g_log.partReady = disabled;
        const auto tank = fixture.Make(PartActor::StaticTypeId);
        const ObjectHandle child = world.ChildActorOf(tank.mount);
        REQUIRE(!child.IsNull());
        REQUIRE(fixture.Enable<Actor>(child, !disabled));
        REQUIRE(fixture.Tick());
        CHECK(g_log.CountOf(ChildEvent::TankStart) == 1);
        CHECK(g_log.CountOf(ChildEvent::PartStart) == 0);
        g_log.partReady = true;
        REQUIRE(fixture.Enable<Actor>(child, true));
        REQUIRE(fixture.Tick());
        CHECK(g_log.CountOf(ChildEvent::PartStart) == 1);
    }
}

// 꺼진 컴포넌트의 자식은 부모 Actor가 시작한 뒤 시작한다.
TEST(WorldChildActor_StartsWithoutItsDisabledComponent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Prepare(PartActor::StaticTypeId);
    REQUIRE(fixture.Enable<Component>(tank.mount, false));
    REQUIRE(world.FinishSpawning(tank.actor));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(g_log.count == 3);
    CHECK(g_log.events[1] == ChildEvent::TankStart);
    CHECK(g_log.events[2] == ChildEvent::PartStart);
}

// 부모 Actor나 컴포넌트를 숨기면 자식도 보이지 않는다. 자식의 값은 그대로다.
TEST(WorldChildActor_HidesWithItsParent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    const ObjectHandle root = fixture.RootOf(child);
    REQUIRE(!root.IsNull());
    CHECK(fixture.IsShown(root));
    const auto hide = [&](bool hidden) noexcept {
        return world.With<Actor>(tank.actor, [hidden](Actor& value) noexcept {
            return value.SetActorHiddenInGame(hidden);
        });
    };
    REQUIRE(hide(true));
    CHECK(!fixture.IsShown(root));
    auto own = world.With<Actor>(child, [](Actor& value) noexcept { return value.IsHidden(); });
    CHECK(own && !own.Value());
    REQUIRE(hide(false));
    CHECK(fixture.IsShown(root));
    REQUIRE(world.With<SceneComponent>(
        tank.mount, [](SceneComponent& value) noexcept { value.SetVisibility(false); }));
    CHECK(!fixture.IsShown(root));
}

#if ROCKS_WITH_EDITOR_DATA
// 편집기에서 부모를 잠시 숨기면 자식과 자식의 자식도 보이지 않는다. 자식의 값은 그대로다.
TEST(WorldChildActor_HidesWithItsParentInTheEditor) {
    Fixture fixture(WorldKind::Editor, false);
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    const ObjectHandle root = fixture.RootOf(child);
    REQUIRE(!root.IsNull());
    CHECK(fixture.IsShown(root));
    for (const bool hidden : {true, false}) {
        REQUIRE(world.With<Actor>(tank.actor, [hidden](Actor& value) noexcept {
            value.SetTemporarilyHiddenInEditor(hidden);
        }));
        CHECK(fixture.IsShown(root) == !hidden);
        auto own = world.With<Actor>(
            child, [](Actor& value) noexcept { return value.IsTemporarilyHiddenInEditor(); });
        CHECK(own && !own.Value());
    }
}
#endif

// 저장 게임은 자식을 따로 담지 않는다. 되살린 부모가 다시 만든다.
TEST(WorldChildActor_IsNotSavedOnItsOwn) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    for (const ObjectHandle actor : {tank.actor, child}) {
        REQUIRE(
            world.With<Actor>(actor, [](Actor& value) noexcept { value.SetSavesWithWorld(true); }));
    }

    auto parentSaves = world.SavesActor(tank.actor);
    auto childSaves = world.SavesActor(child);
    CHECK(parentSaves && parentSaves.Value());
    CHECK(childSaves && !childSaves.Value());
}

// 클라이언트는 복제하지 않는 자식을 스스로 만들고, 복제하는 자식은 서버를 기다린다.
TEST(WorldChildActor_ClientsMakeOnlyUnreplicatedChildren) {
    for (const bool server : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        world.SetHasAuthority(server);
        const auto own = fixture.Make(PartActor::StaticTypeId);
        CHECK(!world.ChildActorOf(own.mount).IsNull());
        const auto shared = fixture.Make(ReplicatedPart::StaticTypeId);
        CHECK(world.HasActor(shared.actor));
        CHECK(world.ChildActorOf(shared.mount).IsNull() != server);
        CHECK(fixture.PartCount() == (server ? 2u : 1u));
        auto made =
            world.With<ChildActorComponent>(shared.mount, [](ChildActorComponent& value) noexcept {
                return value.CreateChildActor();
            });
        CHECK(made.IsOk() == server);
        CHECK(server || made.Error() == ErrorCode::Unsupported);
        REQUIRE(fixture.Tick());
    }
}

// 편집 World도 자식을 만든다. 등록만 하고 게임 hook은 부르지 않는다.
TEST(WorldChildActor_IsMadeInEditorWorlds) {
    Fixture fixture(WorldKind::Editor);
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    CHECK(g_log.count == 0);
    CHECK(fixture.ParentOf(fixture.RootOf(child)) == tank.mount);
    // 저장하는 목록에는 부모만 있다.
    auto saved = world.With<Level>(world.PersistentLevel(), [&](Level& level) noexcept {
        for (const ObjectHandle actor : level.Actors()) {
            if (actor == child) {
                return true;
            }
        }

        return false;
    });
    CHECK(saved && !saved.Value());
}

// 부모만 재생성하면 부착 기록에 자식이 없고 옛 자식은 부모와 함께 끝난다.
TEST(WorldChildActor_RegeneratingTheParentDropsTheChild) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(fixture.Tick());
    ActorRegenerationRecord record(fixture.system);
    REQUIRE(world.CaptureActorRegeneration(tank.actor, record));
    CHECK(record.children.Size() == 0);
    ComponentRegenerationRecord mount(fixture.system);
    REQUIRE(world.CaptureComponentRegeneration(tank.mount, mount));
    CHECK(mount.children.Size() == 0);
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&tank.actor, 1)));
    CHECK(world.IsPendingDestroy(child));
    world.ReleaseRegenerationSlot(tank.actor);
    REQUIRE(fixture.Tick());
    CHECK(!world.HasActor(child));
}

// 자식만 재생성하면 새 자식이 같은 컴포넌트의 자식이 된다.
TEST(WorldChildActor_RegeneratingTheChildKeepsItsParent) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(PartActor::StaticTypeId);
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(fixture.Tick());
    ActorRegenerationRecord record(fixture.system);
    REQUIRE(world.CaptureActorRegeneration(child, record));
    REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&child, 1)));
    CHECK(world.ChildActorOf(tank.mount).IsNull());
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    REQUIRE(fresh);
    CHECK(world.ChildActorOf(tank.mount) == fresh.Value());
    CHECK(world.ParentActorOf(fresh.Value()) == tank.actor);
    REQUIRE(world.FinishSpawning(fresh.Value()));
    world.ReleaseRegenerationSlot(child);
    REQUIRE(world.DestroyActor(tank.actor));
    CHECK(world.IsPendingDestroy(fresh.Value()));
}

// 자식을 끝낸 뒤 부모가 사라졌거나 새 자식이 생겼으면 옛 자식을 다시 만들지 않는다.
TEST(WorldChildActor_RegenerationNeedsAFreeParent) {
    for (const bool destroysParent : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const auto tank = fixture.Make(PartActor::StaticTypeId);
        const ObjectHandle child = world.ChildActorOf(tank.mount);
        REQUIRE(fixture.Tick());
        ActorRegenerationRecord record(fixture.system);
        REQUIRE(world.CaptureActorRegeneration(child, record));
        REQUIRE(world.EndActorsForRegeneration(Span<const ObjectHandle>(&child, 1)));
        if (destroysParent) {
            REQUIRE(world.DestroyActor(tank.actor));
        } else {
            REQUIRE(world.With<ChildActorComponent>(
                tank.mount,
                [](ChildActorComponent& value) noexcept { return value.CreateChildActor(); }));
        }

        auto fresh = world.SpawnActorForRegeneration(record.type, record);
        CHECK(!fresh && fresh.Error() == ErrorCode::Destroyed);
        world.ReleaseRegenerationSlot(child);
        CHECK(fixture.PartCount() == (destroysParent ? 0u : 1u));
        REQUIRE(fixture.Tick());
    }
}

// 등록 전에 편집 경로로 쓴 클래스는 등록할 때 한 번만 쓴다.
TEST(WorldChildActor_EditingBeforeRegistrationMakesOneChild) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Prepare(TypeId{});
    Guid field;
    for (const FieldSchema& schema : GeneratedType<ChildActorComponent>::Schema().fields) {
        if (StringView(schema.toolName.Data(), schema.toolName.Size()) == "childActorClass") {
            field = schema.id;
        }
    }

    REQUIRE(field != Guid{});
    FieldValue value(fixture.system);
    value.kind = ValueKind::ClassReference;
    value.guid = PartActor::StaticTypeId;
    const PathStep step{field};
    REQUIRE(PathWrite(world.Objects(), world.Access(), tank.mount,
                      PropertyPath{Span<const PathStep>(&step, 1)}, value));
    REQUIRE(world.FinishSpawning(tank.actor));
    const ObjectHandle child = world.ChildActorOf(tank.mount);
    REQUIRE(!child.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(world.ChildActorOf(tank.mount) == child);
    CHECK(g_log.CountOf(ChildEvent::PartAwake) == 1);
    CHECK(g_log.CountOf(ChildEvent::PartDestroy) == 0);
}

// 어느 할당이 실패해도 부모와 자식의 연결은 둘 다 있거나 둘 다 없다. 홀로 남는 자식은 없다.
TEST(WorldChildActor_SurvivesAllocationFailure) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 2000; ++attempt) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        const auto tank = fixture.Make(TypeId{});
        REQUIRE(!tank.mount.IsNull());
        fixture.failing.FailOnAttempt(attempt);
        auto changed =
            world.With<ChildActorComponent>(tank.mount, [](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(PartActor::StaticTypeId));
            });
        finished = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();
        const ObjectHandle child = world.ChildActorOf(tank.mount);
        CHECK(fixture.PartCount() == (child.IsNull() ? 0u : 1u));
        CHECK(!finished || (changed && !child.IsNull()));
        CHECK(!changed || !child.IsNull());
        CHECK(world.HasActor(tank.actor));
        REQUIRE(fixture.Tick());
    }

    CHECK(finished);
}

// 받은 자식은 hook보다 먼저 부모에 이어지고, 부모보다 늦게 등록돼도 그대로 남는다.
TEST(WorldChildActor_ReceivedChildLinksBeforeItsHooks) {
    for (const bool parentFirst : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        world.SetHasAuthority(false);
        const auto tank = fixture.Prepare(ReplicatedPart::StaticTypeId, At(3.0, 4.0, 5.0));
        REQUIRE(!parentFirst || world.FinishSpawning(tank.actor));
        CHECK(world.ChildActorOf(tank.mount).IsNull());
        auto child =
            world.SpawnReceivedChildActor(tank.mount, ReplicatedPart::StaticTypeId, SpawnParams{});
        REQUIRE(child);
        CHECK(world.ChildActorOf(tank.mount) == child.Value());
        CHECK(world.ParentComponentOf(child.Value()) == tank.mount);
        CHECK(g_log.CountOf(ChildEvent::PartAwake) == 0);
        REQUIRE(world.MarkActorReceived(child.Value()));
        REQUIRE(parentFirst || world.FinishSpawning(tank.actor));
        CHECK(world.ChildActorOf(tank.mount) == child.Value());
        REQUIRE(world.FinishSpawning(child.Value()));
        CHECK(g_log.parentAtAwake == tank.actor);

        // 뒤늦게 닿은 클래스의 값이나 이쪽의 요청은 연결을 끊지 않는다.
        const auto refused = [&](auto&& request) noexcept {
            auto result = world.With<ChildActorComponent>(tank.mount, request);
            return !result && result.Error() == ErrorCode::Unsupported &&
                   world.ChildActorOf(tank.mount) == child.Value();
        };
        CHECK(
            refused([](ChildActorComponent& value) noexcept { return value.CreateChildActor(); }));
        CHECK(
            refused([](ChildActorComponent& value) noexcept { return value.DestroyChildActor(); }));
        for (const TypeId other : {PartActor::StaticTypeId, TypeId{}}) {
            CHECK(refused([other](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(other));
            }));
        }

        CHECK(world.ParentActorOf(child.Value()) == tank.actor);
        REQUIRE(fixture.Tick());
        CHECK(fixture.PartCount() == 1);
    }
}

// 부모나 컴포넌트를 없애도 받은 자식은 남는다. 그 뒤로는 부모를 따르지 않는다.
TEST(WorldChildActor_ReceivedChildOutlivesItsParent) {
    for (const bool wholeParent : {true, false}) {
        for (const bool started : {true, false}) {
            Fixture fixture;
            REQUIRE(fixture.valid);
            World& world = *fixture.world;
            world.SetHasAuthority(false);
            const auto tank = fixture.Prepare(ReplicatedPart::StaticTypeId);
            REQUIRE(fixture.Enable<Actor>(tank.actor, started));
            REQUIRE(world.FinishSpawning(tank.actor));
            auto child = world.SpawnReceivedChildActor(tank.mount, ReplicatedPart::StaticTypeId,
                                                       SpawnParams{});
            REQUIRE(child && world.MarkActorReceived(child.Value()));
            auto scene = world.AddComponent<PartScene>(child.Value());
            REQUIRE(scene && world.FinishSpawning(child.Value()));
            REQUIRE(world.With<SceneComponent>(
                tank.mount, [](SceneComponent& value) noexcept { value.SetVisibility(false); }));
            REQUIRE(fixture.Tick());
            CHECK(g_log.CountOf(ChildEvent::PartStart) == (started ? 1u : 0u));
            CHECK(!fixture.IsShown(scene.Value()));

            const uint32 changes = g_log.visibilityChanges;
            REQUIRE(wholeParent ? world.DestroyActor(tank.actor)
                                : world.DestroyComponent(tank.mount));

            CHECK(world.ParentComponentOf(child.Value()).IsNull());
            CHECK(world.ChildActorOf(tank.mount).IsNull());
            REQUIRE(fixture.Tick());
            REQUIRE(fixture.Tick());
            CHECK(world.HasActor(child.Value()) && !world.IsPendingDestroy(child.Value()));
            CHECK(g_log.CountOf(ChildEvent::PartStart) == 1);
            CHECK(g_log.CountOf(ChildEvent::PartDestroy) == 0);
            CHECK(fixture.IsShown(scene.Value()));
            CHECK(g_log.visibilityChanges > changes);
        }
    }
}

// 컴포넌트만 재생성하면 받은 자식은 새 컴포넌트의 자식으로 남는다.
TEST(WorldChildActor_RegeneratingTheComponentKeepsItsReceivedChild) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    world.SetHasAuthority(false);
    // 클래스가 복제하지 않아, 잇지 못하면 새 컴포넌트가 자식을 따로 만든다.
    const auto tank = fixture.Make(TypeId{});
    auto child =
        world.SpawnReceivedChildActor(tank.mount, ReplicatedPart::StaticTypeId, SpawnParams{});
    REQUIRE(child && world.MarkActorReceived(child.Value()));
    REQUIRE(world.FinishSpawning(child.Value()));
    REQUIRE(fixture.Tick());
    ComponentRegenerationRecord record(fixture.system);
    REQUIRE(world.CaptureComponentRegeneration(tank.mount, record));
    CHECK(record.receivedChild == child.Value());
    REQUIRE(world.EndComponentsForRegeneration(Span<const ObjectHandle>(&tank.mount, 1)));
    CHECK(world.HasActor(child.Value()) && !world.IsPendingDestroy(child.Value()));
    auto fresh = world.AddComponentForRegeneration(tank.actor, record.type, record);
    REQUIRE(fresh);
    struct Pair {
        ObjectHandle old;
        ObjectHandle fresh;
    };

    Pair pair{tank.mount, fresh.Value()};
    const ActorRegenerationRemap remap = [](void* user, ObjectHandle old) noexcept {
        const Pair& moved = *static_cast<const Pair*>(user);
        return old == moved.old ? moved.fresh : old;
    };
    REQUIRE(world.RestoreComponentRegeneration(fresh.Value(), record, remap, &pair));
    CHECK(world.ChildActorOf(fresh.Value()) == child.Value());
    REQUIRE(world.FinishComponentRegeneration(fresh.Value()));
    REQUIRE(world.RemapRegeneratedHandles(remap, &pair));
    REQUIRE(fixture.Tick());
    CHECK(world.ChildActorOf(fresh.Value()) == child.Value());
    CHECK(world.ParentActorOf(child.Value()) == tank.actor);
    CHECK(fixture.PartCount() == 1);
    CHECK(g_log.CountOf(ChildEvent::PartDestroy) == 0);
}

// 새 자식이 먼저 오면 그것으로 잇고 받은 옛 자식은 남긴다. 이쪽이 만든 자식이었으면 없앤다. 같은
// 자리의 새 자식이 같은 ID를 받는지는 WorldChildActorIdentityTests가 본다.
TEST(WorldChildActor_ReceivedChildReplacesThePrevious) {
    for (const bool local : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        world.SetHasAuthority(false);
        const auto tank =
            fixture.Make(local ? PartActor::StaticTypeId : ReplicatedPart::StaticTypeId);
        if (!local) {
            auto first = world.SpawnReceivedChildActor(tank.mount, ReplicatedPart::StaticTypeId,
                                                       SpawnParams{});
            REQUIRE(first && world.MarkActorReceived(first.Value()));
            REQUIRE(world.FinishSpawning(first.Value()));
        }

        const ObjectHandle previous = world.ChildActorOf(tank.mount);
        REQUIRE(!previous.IsNull());
        auto next =
            world.SpawnReceivedChildActor(tank.mount, OtherPart::StaticTypeId, SpawnParams{});
        REQUIRE(next && world.MarkActorReceived(next.Value()));
        REQUIRE(world.FinishSpawning(next.Value()));
        CHECK(world.ChildActorOf(tank.mount) == next.Value());
        CHECK(world.ParentActorOf(previous).IsNull() || local);
        CHECK(world.IsPendingDestroy(previous) == local);
        // 서버의 파괴가 옛 자식을 없애도 새 연결은 그대로다.
        REQUIRE(local || world.DestroyActor(previous));
        REQUIRE(fixture.Tick());
        CHECK(!world.HasActor(previous));
        CHECK(world.ChildActorOf(tank.mount) == next.Value());
    }
}

// 권한 World와 줄 수 없는 인자는 거부하고, 없어지는 부모에는 만들지 않는다.
TEST(WorldChildActor_ReceivedChildChecksItsArguments) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const auto tank = fixture.Make(TypeId{});
    const auto spawn = [&](const SpawnParams& params) noexcept {
        auto child = world.SpawnReceivedChildActor(tank.mount, PartActor::StaticTypeId, params);
        return child ? ErrorCode::None : child.Error();
    };
    CHECK(spawn(SpawnParams{}) == ErrorCode::InvalidArgument);
    world.SetHasAuthority(false);
    SpawnParams named;
    named.entityGuid = Guid{1, 2};
    CHECK(spawn(named) == ErrorCode::InvalidArgument);
    CHECK(!world.SpawnReceivedChildActor(tank.root, PartActor::StaticTypeId, SpawnParams{}));
    REQUIRE(world.DestroyActor(tank.actor));
    CHECK(spawn(SpawnParams{}) == ErrorCode::Destroyed);
    CHECK(fixture.PartCount() == 0);
}

// 어느 할당이 실패해도 이어지지 않은 새 Actor가 남지 않는다.
TEST(WorldChildActor_ReceivedChildSurvivesAllocationFailure) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 2000; ++attempt) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        world.SetHasAuthority(false);
        const auto tank = fixture.Make(TypeId{});
        fixture.failing.FailOnAttempt(attempt);
        auto child =
            world.SpawnReceivedChildActor(tank.mount, PartActor::StaticTypeId, SpawnParams{});
        finished = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();
        CHECK(fixture.PartCount() == (child ? 1u : 0u));
        CHECK(world.ChildActorOf(tank.mount).IsNull() != child.IsOk());
        CHECK(!finished || child);
        REQUIRE(fixture.Tick());
    }

    CHECK(finished);
}

} // namespace world_child_actor_tests_file
