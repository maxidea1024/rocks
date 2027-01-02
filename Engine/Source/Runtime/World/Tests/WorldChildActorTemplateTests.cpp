#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/ChildTemplateFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 자식 Actor 템플릿(Docs/Design/EngineRuntime 47.12절 CHA2)의 시험이다: 수집과 적용의 왕복, 담지
// 않는 값과 담지 못하는 값, 바꾸기, 클래스 바꾸기, 공개 전 콜백의 실패, 할당 실패.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
using world_fixture::TemplateBarrel;
using world_fixture::TemplateBaseActor;
using world_fixture::TemplateLampActor;
using world_fixture::TemplatePartComponent;
using world_fixture::TemplateTurretActor;
namespace world_child_actor_template_tests_file {
namespace {

constexpr AssetId NearIcon{0x51, 0x1};
constexpr AssetId FarIcon{0x51, 0x2};

struct Fixture {
    Fixture() noexcept : failing(system), types(failing), modules(types, failing) {
        bool ready = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "Test";
        desc.kind = WorldKind::Editor;
        desc.context = {0x43484132ull, 1};
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        if (ready && created) {
            world = Move(created.Value());
            valid = world->Initialize().IsOk();
        }
    }

    ~Fixture() {
        failing.DisableFailure();
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(types.PropertyBags().Collect());
        CHECK(types.PropertyBags().Count() == 0);
        CHECK(modules.Unregister().IsOk());
    }

    // 기본값에서 여러 값을 바꾼 터릿이다.
    ObjectHandle MakeTurret() noexcept {
        auto spawned = world->SpawnActor<TemplateTurretActor>();
        if (!spawned) {
            return {};
        }

        ObjectHandle root;
        ObjectHandle part;
        CHECK(world->With<TemplateTurretActor>(spawned.Value(),
                                               [&](TemplateTurretActor& turret) noexcept {
                                                   root = turret.Root();
                                                   part = turret.Part();
                                                   turret.power = 9;
                                                   turret.barrel.length = 4.0f;
                                                   turret.icon.asset = NearIcon;
                                                   turret.farIcon.asset = FarIcon;
                                                   turret.heat = 3;
                                                   return turret.title.TryAssign("Big");
                                               }));
        CHECK(world->With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(
                Transform(Quatd::Identity(), Vec3d(5.0, 6.0, 7.0), Vec3d::Splat(2.0)));
        }));
        CHECK(world->With<TemplatePartComponent>(part, [](TemplatePartComponent& value) noexcept {
            TemplateBarrel barrel;
            barrel.length = 8.0f;
            barrel.count = 2;
            return value.barrels.TryPushBack(barrel);
        }));
        return spawned.Value();
    }

    // childClass를 자식으로 두는 컴포넌트를 가진 Actor다.
    ObjectHandle MakeMount(TypeId childClass) noexcept {
        auto actor = world->SpawnActorDeferred<Actor>();
        if (!actor) {
            return {};
        }

        auto mount = world->AddComponent<ChildActorComponent>(actor.Value());
        if (!mount) {
            return {};
        }

        CHECK(world->With<Actor>(actor.Value(), [&mount](Actor& value) noexcept {
            return value.SetRootComponent(mount.Value());
        }));
        CHECK(world->With<ChildActorComponent>(
            mount.Value(), [childClass](ChildActorComponent& value) noexcept {
                return value.SetChildActorClass(ClassRef<Actor>(childClass));
            }));
        CHECK(world->FinishSpawning(actor.Value()));
        return mount.Value();
    }

    Result<void> SetTemplate(ObjectHandle mount,
                             const Array<ChildActorTemplatePart>& parts) noexcept {
        return world->With<ChildActorComponent>(mount,
                                                [&parts](ChildActorComponent& value) noexcept {
                                                    return value.SetChildActorTemplate(parts);
                                                });
    }

    usize ActorCount() noexcept {
        auto count = world->With<Level>(world->PersistentLevel(), [](Level& level) noexcept {
            return level.Actors().Size() + level.SpawnedActors().Size();
        });
        return count ? count.Value() : 0;
    }

    SystemAllocator system;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool valid = false;
};

// 묶음 하나가 필드 하나인지와 그 이름이 있는지다.
bool Holds(Span<const PropertyBag> bags, StringView name) noexcept {
    for (const PropertyBag& bag : bags) {
        if (bag.Descs().Size() == 1 && bag.FindDescByName(name) != nullptr) {
            return true;
        }
    }

    return false;
}

} // namespace

// 바꾼 값만 담고, 자식은 처음부터 그 값으로 만들어진다. 루트의 자리는 컴포넌트가 정하고 scale은
// 템플릿이 정한다.
TEST(WorldChildActorTemplate_RoundTrips) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const ObjectHandle turret = fixture.MakeTurret();
    REQUIRE(!turret.IsNull());
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(turret, parts));
    REQUIRE(parts.Size() == 3);
    CHECK(parts[0].subobject == Guid{});
    CHECK(parts[0].values.Size() == 4);
    CHECK(Holds(parts[0].values.View(), "power"));
    CHECK(Holds(parts[0].values.View(), "title"));
    CHECK(Holds(parts[0].values.View(), "barrel"));
    CHECK(Holds(parts[0].values.View(), "icon"));
    CHECK(parts[0].lazyValues.Size() == 1);
    CHECK(Holds(parts[0].lazyValues.View(), "farIcon"));
    CHECK(parts[1].values.Size() == 1);
    CHECK(Holds(parts[1].values.View(), "relativeTransform"));
    CHECK(parts[2].values.Size() == 1);
    CHECK(Holds(parts[2].values.View(), "barrels"));

    const ObjectHandle mount = fixture.MakeMount(ObjectTypeIdOf<TemplateTurretActor>());
    REQUIRE(!mount.IsNull());
    REQUIRE(fixture.SetTemplate(mount, parts));
    const ObjectHandle child = world.ChildActorOf(mount);
    REQUIRE(!child.IsNull());
    ObjectHandle root;
    ObjectHandle part;
    auto same = world.With<TemplateTurretActor>(child, [&](TemplateTurretActor& value) noexcept {
        root = value.Root();
        part = value.Part();
        return value.power == 9 && value.title.View() == "Big" && value.barrel.length == 4.0f &&
               value.barrel.count == 1 && value.icon.asset == NearIcon &&
               value.farIcon.asset == FarIcon && value.heat == 0;
    });
    CHECK(same && same.Value());
    auto placed = world.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
        return scene.RelativeTransform().translation == Vec3d::Zero() &&
               scene.WorldScale3D() == Vec3d::Splat(2.0);
    });
    CHECK(placed && placed.Value());
    auto barrels =
        world.With<TemplatePartComponent>(part, [](TemplatePartComponent& value) noexcept {
            return value.barrels.Size() == 1 && value.barrels[0].length == 8.0f &&
                   value.barrels[0].count == 2;
        });
    CHECK(barrels && barrels.Value());

    // 만들어진 자식에서 다시 모으면 같은 템플릿이라 자식을 다시 만들지 않는다.
    Array<ChildActorTemplatePart> again(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(child, again));
    REQUIRE(fixture.SetTemplate(mount, again));
    CHECK(world.ChildActorOf(mount) == child);
}

// 받은 자식도 이쪽 컴포넌트의 템플릿을 공개 전에 받는다.
TEST(WorldChildActorTemplate_ReceivedChildGetsTheTemplate) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(fixture.MakeTurret(), parts));
    const ObjectHandle mount = fixture.MakeMount(TypeId{});
    REQUIRE(!mount.IsNull() && fixture.SetTemplate(mount, parts));
    world.SetHasAuthority(false);
    auto child =
        world.SpawnReceivedChildActor(mount, ObjectTypeIdOf<TemplateTurretActor>(), SpawnParams{});
    REQUIRE(child);
    auto power = world.With<TemplateTurretActor>(
        child.Value(), [](TemplateTurretActor& value) noexcept { return value.power; });
    CHECK(power && power.Value() == 9);
    REQUIRE(world.FinishSpawning(child.Value()));
}

// 기본값 그대로면 담을 것이 없고, 객체 참조가 있으면 담지 않고 알린다.
TEST(WorldChildActorTemplate_RefusesObjectReferences) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    auto turret = world.SpawnActor<TemplateTurretActor>();
    REQUIRE(turret);
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(turret.Value(), parts));
    CHECK(parts.IsEmpty());
    REQUIRE(world.With<TemplateTurretActor>(turret.Value(),
                                            [&turret](TemplateTurretActor& value) noexcept {
                                                value.power = 6;
                                                value.target = WeakObjectRef<Actor>(turret.Value());
                                            }));
    auto captured = world.CaptureChildActorTemplate(turret.Value(), parts);
    REQUIRE(!captured);
    CHECK(captured.Error() == ErrorCode::Unsupported);
    CHECK(parts.IsEmpty());
    captured = world.CaptureChildActorTemplate(ObjectHandle{}, parts);
    REQUIRE(!captured);
    CHECK(captured.Error() == ErrorCode::StaleHandle);
}

// ReadOnly 값도 저장하는 값이라 담는다. 영속 ID는 담지 않는다.
TEST(WorldChildActorTemplate_KeepsReadOnlyValues) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    auto turret = world.SpawnActor<TemplateTurretActor>();
    REQUIRE(turret);
    ObjectHandle root;
    REQUIRE(world.With<TemplateTurretActor>(
        turret.Value(), [&root](TemplateTurretActor& value) noexcept { root = value.Root(); }));
    REQUIRE(world.With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Stationary);
    }));
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(turret.Value(), parts));
    REQUIRE(parts.Size() == 1);
    CHECK(parts[0].values.Size() == 1);
    CHECK(Holds(parts[0].values.View(), "mobility"));
}

// 배열이 Record의 기본 한도(값 하나 4 MiB)보다 커도 담고 쓴다. 원소 하나가 116 byte라 약 6.6
// MiB이고, 개수는 배열 필드의 기본 상한(DefaultMaxElements)보다 작다.
TEST(WorldChildActorTemplate_CarriesLargeArrays) {
    constexpr usize Count = 60000;
    static_assert(Count <= DefaultMaxElements);
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    auto turret = world.SpawnActor<TemplateTurretActor>();
    REQUIRE(turret);
    const auto partOf = [&world](ObjectHandle actor) noexcept {
        auto part = world.With<TemplateTurretActor>(
            actor, [](TemplateTurretActor& value) noexcept { return value.Part(); });
        return part ? part.Value() : ObjectHandle{};
    };
    REQUIRE(world.With<TemplatePartComponent>(
        partOf(turret.Value()),
        [](TemplatePartComponent& value) noexcept { return value.barrels.TryResize(Count); }));
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(turret.Value(), parts));
    const ObjectHandle mount = fixture.MakeMount(ObjectTypeIdOf<TemplateTurretActor>());
    REQUIRE(!mount.IsNull());
    REQUIRE(fixture.SetTemplate(mount, parts));
    auto size = world.With<TemplatePartComponent>(
        partOf(world.ChildActorOf(mount)),
        [](TemplatePartComponent& value) noexcept { return value.barrels.Size(); });
    CHECK(size && size.Value() == Count);
}

// 클래스를 바꾸면 공통 기반의 값만 쓰인다. 템플릿은 그대로라 되돌리면 나머지도 돌아온다.
TEST(WorldChildActorTemplate_ChangingTheClassKeepsSharedValues) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    const ObjectHandle turret = fixture.MakeTurret();
    REQUIRE(!turret.IsNull());
    REQUIRE(world.SetTickPriority(turret, 8));
    Array<ChildActorTemplatePart> parts(fixture.system);
    REQUIRE(world.CaptureChildActorTemplate(turret, parts));
    const ObjectHandle mount = fixture.MakeMount(ObjectTypeIdOf<TemplateTurretActor>());
    REQUIRE(!mount.IsNull());
    REQUIRE(fixture.SetTemplate(mount, parts));
    const auto change = [&](TypeId type) noexcept {
        return world.With<ChildActorComponent>(mount, [type](ChildActorComponent& value) noexcept {
            return value.SetChildActorClass(ClassRef<Actor>(type));
        });
    };
    REQUIRE(change(ObjectTypeIdOf<TemplateLampActor>()));
    auto lamp = world.With<TemplateLampActor>(
        world.ChildActorOf(mount), [](TemplateLampActor& value) noexcept {
            return value.power == 9 && value.GetTickSettings().priority == 8;
        });
    CHECK(lamp && lamp.Value());
    REQUIRE(change(ObjectTypeIdOf<TemplateTurretActor>()));
    auto back = world.With<TemplateTurretActor>(
        world.ChildActorOf(mount),
        [](TemplateTurretActor& value) noexcept { return value.title.View() == "Big"; });
    CHECK(back && back.Value());

    // 빈 템플릿이면 기본값으로 돌아간다.
    const ObjectHandle before = world.ChildActorOf(mount);
    REQUIRE(fixture.SetTemplate(mount, Array<ChildActorTemplatePart>(fixture.system)));
    CHECK(world.ChildActorOf(mount) != before);
    auto plain = world.With<TemplateTurretActor>(
        world.ChildActorOf(mount), [](TemplateTurretActor& value) noexcept {
            return value.power == 5 && value.title.IsEmpty() &&
                   value.GetTickSettings().priority == 3;
        });
    CHECK(plain && plain.Value());
}

// 공개 전 콜백이 실패하면 Actor가 생기지 않는다.
TEST(WorldSpawnPrepare_FailureMakesNoActor) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    World& world = *fixture.world;
    struct Seen {
        ObjectHandle actor;
        usize subobjects = 0;
    };

    Seen seen;
    SpawnParams params;
    params.user = &seen;
    params.prepare = [](ConstructionContext&, ObjectHandle actor,
                        Span<const ObjectHandle> subobjects, void* user) noexcept -> Result<void> {
        *static_cast<Seen*>(user) = Seen{actor, subobjects.Size()};
        return Result<void>::Failure(ErrorCode::NotFound);
    };
    const usize before = fixture.ActorCount();
    auto spawned = world.SpawnActor<TemplateTurretActor>(params);
    REQUIRE(!spawned);
    CHECK(spawned.Error() == ErrorCode::NotFound);
    CHECK(!seen.actor.IsNull());
    CHECK(seen.subobjects == 2);
    CHECK(fixture.ActorCount() == before);
}

// 어느 할당이 실패해도 자식은 템플릿의 값을 모두 가졌거나 없다.
TEST(WorldChildActorTemplate_SurvivesAllocationFailure) {
    bool finished = false;
    for (uint64 attempt = 1; !finished && attempt < 4000; ++attempt) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        World& world = *fixture.world;
        Array<ChildActorTemplatePart> parts(fixture.system);
        REQUIRE(world.CaptureChildActorTemplate(fixture.MakeTurret(), parts));
        const ObjectHandle mount = fixture.MakeMount(ObjectTypeIdOf<TemplateTurretActor>());
        REQUIRE(!mount.IsNull());
        fixture.failing.FailOnAttempt(attempt);
        auto set = fixture.SetTemplate(mount, parts);
        finished = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();
        const ObjectHandle child = world.ChildActorOf(mount);
        bool changed = false;
        (void)world.With<ChildActorComponent>(mount, [&](ChildActorComponent& value) noexcept {
            changed = !value.ChildActorTemplate().IsEmpty();
        });
        CHECK(!set || !child.IsNull());
        if (child.IsNull()) {
            continue;
        }

        auto whole =
            world.With<TemplateTurretActor>(child, [changed](TemplateTurretActor& value) noexcept {
                return changed ? value.power == 9 && value.title.View() == "Big" &&
                                     value.barrel.length == 4.0f
                               : value.power == 5 && value.title.IsEmpty() &&
                                     value.barrel.length == 1.0f;
            });
        CHECK(whole && whole.Value());
    }

    CHECK(finished);
}
} // namespace world_child_actor_template_tests_file
#endif
