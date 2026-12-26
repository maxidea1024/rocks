#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <math.h>

// 붙어 있던 부모가 없어질 때 살아남는 자식이 월드 자리를 지키는지 본다(Docs/Design/EngineRuntime
// ERD210, 게임 네트워킹 6.34절).
using namespace rocks;
namespace world_attachment_destroy_tests_file {
namespace {

constexpr double Tolerance = 1.0e-6;

bool NearVector(const Vec3d& value, const Vec3d& expected) noexcept {
    return fabs(value.x - expected.x) <= Tolerance && fabs(value.y - expected.y) <= Tolerance &&
           fabs(value.z - expected.z) <= Tolerance;
}

bool SameRotation(const Quatd& left, const Quatd& right) noexcept {
    const double dot = left.x * right.x + left.y * right.y + left.z * right.z + left.w * right.w;
    return fabs(fabs(dot) - 1.0) <= Tolerance;
}

// 끝나는 동안 붙어 있는 자식을 찾는 Actor다.
struct EndingLog {
    ObjectHandle watchedParent;
    uint32 childrenAtDestroy = 0;
    // 끝 hook이 본 자기 자리다.
    static constexpr uint32 MaxPlaces = 2;
    Vec3d places[MaxPlaces];
    uint32 placeCount = 0;
};

EndingLog g_ending;

class WatchingActor final : public Actor {
    ROCKS_NATIVE_TYPE(WatchingActor, Actor, 0x6b1d0e52c97a4f38ull, 0x90f3a7c65e2b8d14ull)

public:
    explicit WatchingActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

protected:
    void OnDestroy(EndPlayReason) noexcept override {
        auto count = GetWorld().With<SceneComponent>(
            g_ending.watchedParent, [](SceneComponent& scene) noexcept {
                return static_cast<uint32>(scene.Children().Size());
            });
        g_ending.childrenAtDestroy = count ? count.Value() : 0;
        if (g_ending.placeCount < EndingLog::MaxPlaces) {
            g_ending.places[g_ending.placeCount++] = ActorLocation();
        }
    }
};

// 이동 통지를 받으면 한 번, 정해 둔 자식을 정해 둔 부모에 붙이려 하거나 뗀다.
struct MoveHook {
    ObjectHandle attachChild;
    ObjectHandle attachParent;
    ObjectHandle detachChild;
    ErrorCode attachError = ErrorCode::None;
    uint32 updates = 0;
};

MoveHook g_move;

class HookedScene final : public SceneComponent {
    ROCKS_NATIVE_TYPE(HookedScene, SceneComponent, 0x21c8f4b06d3e7a95ull, 0xe47a19d80b5c2f63ull)

public:
    explicit HookedScene(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

protected:
    void OnTransformUpdated() noexcept override {
        ++g_move.updates;
        const MoveHook hook = g_move;
        g_move.attachChild = ObjectHandle{};
        g_move.detachChild = ObjectHandle{};
        if (!hook.attachChild.IsNull()) {
            auto attached = GetWorld().With<SceneComponent>(
                hook.attachChild, [&hook](SceneComponent& scene) noexcept {
                    return scene.AttachTo(hook.attachParent);
                });
            g_move.attachError = attached.Error();
        }

        if (!hook.detachChild.IsNull()) {
            CHECK(GetWorld().With<SceneComponent>(
                hook.detachChild, [](SceneComponent& scene) noexcept {
                    return scene.Detach(AttachmentRule::KeepWorld);
                }));
        }
    }
};

struct Fixture {
    explicit Fixture(bool playing = true) noexcept
        : failing(system), types(failing), modules(types, failing) {
        g_ending = EndingLog{};
        g_move = MoveHook{};
        bool ready = RegisterWorldTypes(modules).IsOk() && Register<WatchingActor>() &&
                     Register<HookedScene>();
        WorldDesc desc;
        desc.name = "Test";
        desc.context = {0x45524432ull, 1};
        auto created = UniquePtr<World>::TryMake(failing, failing, types, desc);
        ready = ready && created;
        if (ready) {
            world = Move(created.Value());
            ready = world->Initialize().IsOk() && (!playing || world->BeginPlay().IsOk());
        }

        valid = ready;
    }

    ~Fixture() {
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

    // relative에 둔 루트 하나를 가진 Actor다. 루트를 돌려준다.
    template <class ActorType = Actor, class SceneType = SceneComponent>
    ObjectHandle Spawn(const Transform& relative, const SpawnParams& params = {}) noexcept {
        auto actor = world->SpawnActorDeferred<ActorType>(params);
        if (!actor) {
            return {};
        }

        const ObjectHandle root = Add<SceneType>(actor.Value(), relative);
        auto placed = world->With<Actor>(
            actor.Value(), [root](Actor& value) noexcept { return value.SetRootComponent(root); });
        return placed && world->FinishSpawning(actor.Value()) ? root : ObjectHandle{};
    }

    template <class SceneType = SceneComponent>
    ObjectHandle Add(ObjectHandle actor, const Transform& relative) noexcept {
        auto scene = world->AddComponent<SceneType>(actor);
        if (!scene) {
            return {};
        }

        auto placed =
            world->With<SceneComponent>(scene.Value(), [&](SceneComponent& value) noexcept {
                return value.SetRelativeTransform(relative);
            });
        return placed ? scene.Value() : ObjectHandle{};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return world
            ->With<SceneComponent>(
                child, [&](SceneComponent& scene) noexcept { return scene.AttachTo(parent); })
            .IsOk();
    }

    ObjectHandle ActorOf(ObjectHandle scene) noexcept {
        auto owner = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    ObjectHandle ParentOf(ObjectHandle scene) noexcept {
        auto parent = world->With<SceneComponent>(
            scene, [](SceneComponent& value) noexcept { return value.Parent(); });
        CHECK(parent);
        return parent ? parent.Value() : ObjectHandle{};
    }

    Transform WorldOf(ObjectHandle scene) noexcept {
        auto transform = world->With<SceneComponent>(scene, [](SceneComponent& value) noexcept {
            return value.WorldTransformOrComponents();
        });
        CHECK(transform);
        return transform ? transform.Value() : Transform::Identity();
    }

    // 자리가 expected 그대로다.
    bool Kept(ObjectHandle scene, const Transform& expected) noexcept {
        const Transform now = WorldOf(scene);
        return NearVector(now.translation, expected.translation) &&
               NearVector(now.scale, expected.scale) &&
               SameRotation(now.rotation, expected.rotation);
    }

    bool Tick() noexcept {
        return world->Tick(1.0 / 60.0).IsOk();
    }

    static constexpr uint32 MaxTokens = 2;
    SystemAllocator system;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[MaxTokens];
    uint32 tokenCount = 0;
    UniquePtr<World> world;
    bool valid = false;
};

Transform At(double x, double y, double z) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, y, z), Vec3d::One());
}

// yaw 90, scale 2인 자리다.
Transform Turned(double x, double y, double z) noexcept {
    return Transform(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(), Vec3d(x, y, z),
                     Vec3d(2.0, 2.0, 2.0));
}

} // namespace

// 부모 Actor가 없어지면 다른 Actor의 자식은 보이던 자리에 루트로 남는다. 부모의 끝 hook에서는 아직
// 붙어 있다.
TEST(WorldAttachmentDestroy_OtherActorsStayInPlace) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const ObjectHandle parent = fixture.Spawn<WatchingActor>(Turned(1000.0, 0.0, 300.0));
    const ObjectHandle arm = fixture.Add(fixture.ActorOf(parent), At(50.0, 0.0, 0.0));
    const ObjectHandle rider = fixture.Spawn(At(10.0, 0.0, 0.0));
    const ObjectHandle held = fixture.Spawn(At(0.0, 5.0, 0.0));
    REQUIRE(!parent.IsNull() && !arm.IsNull() && !rider.IsNull() && !held.IsNull());
    REQUIRE(fixture.Attach(arm, parent) && fixture.Attach(rider, parent) &&
            fixture.Attach(held, arm));
    const Transform riderPlace = fixture.WorldOf(rider);
    const Transform heldPlace = fixture.WorldOf(held);
    CHECK(NearVector(riderPlace.translation, Vec3d(1000.0, 20.0, 300.0)));
    CHECK(NearVector(heldPlace.translation, Vec3d(990.0, 100.0, 300.0)));

    g_ending.watchedParent = parent;
    REQUIRE(fixture.world->DestroyActor(fixture.ActorOf(parent)));
    REQUIRE(fixture.Tick());
    CHECK(g_ending.childrenAtDestroy == 2);
    CHECK(fixture.ParentOf(rider).IsNull() && fixture.Kept(rider, riderPlace));
    CHECK(fixture.ParentOf(held).IsNull() && fixture.Kept(held, heldPlace));
    REQUIRE(fixture.world->Shutdown());
}

// 바깥 조상이 살아 있으면 거기에 붙어 계속 따라간다. 함께 없어지는 조상은 건너뛴다.
TEST(WorldAttachmentDestroy_MovesToTheNearestSurvivingAncestor) {
    for (const bool innerFirst : {true, false}) {
        Fixture fixture;
        REQUIRE(fixture.valid);
        const ObjectHandle outer = fixture.Spawn(At(100.0, 0.0, 0.0));
        const ObjectHandle middle = fixture.Spawn(Turned(10.0, 0.0, 0.0));
        const ObjectHandle inner = fixture.Spawn(At(5.0, 0.0, 0.0));
        const ObjectHandle rider = fixture.Spawn(At(1.0, 2.0, 3.0));
        REQUIRE(!outer.IsNull() && !middle.IsNull() && !inner.IsNull() && !rider.IsNull());
        REQUIRE(fixture.Attach(middle, outer) && fixture.Attach(inner, middle) &&
                fixture.Attach(rider, inner));
        const Transform place = fixture.WorldOf(rider);

        const ObjectHandle first = fixture.ActorOf(innerFirst ? inner : middle);
        const ObjectHandle second = fixture.ActorOf(innerFirst ? middle : inner);
        REQUIRE(fixture.world->DestroyActor(first) && fixture.world->DestroyActor(second));
        REQUIRE(fixture.Tick());
        CHECK(fixture.ParentOf(rider) == outer);
        CHECK(fixture.Kept(rider, place));

        REQUIRE(fixture.world->With<SceneComponent>(outer, [](SceneComponent& scene) noexcept {
            return scene.SetRelativeLocation(Vec3d(200.0, 0.0, 0.0));
        }));
        CHECK(NearVector(fixture.WorldOf(rider).translation,
                         place.translation + Vec3d(100.0, 0.0, 0.0)));
        REQUIRE(fixture.world->Shutdown());
    }
}

// component 하나만 없애면 같은 Actor의 자식도 자리를 지킨다.
TEST(WorldAttachmentDestroy_ComponentsKeepTheirChildren) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const ObjectHandle root = fixture.Spawn(At(100.0, 0.0, 0.0));
    const ObjectHandle actor = fixture.ActorOf(root);
    const ObjectHandle arm = fixture.Add(actor, Turned(10.0, 0.0, 0.0));
    const ObjectHandle own = fixture.Add(actor, At(5.0, 0.0, 0.0));
    const ObjectHandle rider = fixture.Spawn(At(0.0, 5.0, 0.0));
    REQUIRE(!root.IsNull() && !arm.IsNull() && !own.IsNull() && !rider.IsNull());
    REQUIRE(fixture.Attach(arm, root) && fixture.Attach(own, arm) && fixture.Attach(rider, arm));
    const Transform ownPlace = fixture.WorldOf(own);
    const Transform riderPlace = fixture.WorldOf(rider);
    REQUIRE(fixture.world->DestroyComponent(arm));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ParentOf(own) == root && fixture.Kept(own, ownPlace));
    CHECK(fixture.ParentOf(rider) == root && fixture.Kept(rider, riderPlace));
    REQUIRE(fixture.world->Shutdown());
}

// 움직일 수 없는 자식도 튀지 않는다. 월드 행렬을 나눌 수 없는 자리(비균일 scale 아래의 회전)는
// 성분별로 지킨다.
TEST(WorldAttachmentDestroy_StaticAndSkewedChildrenStay) {
    Fixture fixture(false);
    REQUIRE(fixture.valid);
    const Quatd turned = Rotator<double>(0.0, 45.0, 0.0).ToQuaternion();
    const ObjectHandle parent =
        fixture.Spawn(Transform(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d(3.0, 1.0, 1.0)));
    const ObjectHandle rider =
        fixture.Spawn(Transform(turned, Vec3d(10.0, 5.0, 0.0), Vec3d::One()));
    REQUIRE(!parent.IsNull() && !rider.IsNull());
    REQUIRE(fixture.Attach(rider, parent));
    for (const ObjectHandle scene : {parent, rider}) {
        REQUIRE(fixture.world->With<SceneComponent>(scene, [](SceneComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Static);
        }));
    }

    auto exact = fixture.world->With<SceneComponent>(
        rider, [](SceneComponent& scene) noexcept { return scene.TryWorldTransform(); });
    REQUIRE(!exact);
    const Transform place = fixture.WorldOf(rider);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(fixture.world->DestroyActor(fixture.ActorOf(parent)));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ParentOf(rider).IsNull());
    CHECK(NearVector(place.translation, Vec3d(130.0, 5.0, 0.0)));
    CHECK(fixture.Kept(rider, place));
    REQUIRE(fixture.world->Shutdown());
}

// Level을 내려도 다른 Level에 남는 자식은 자리를 지킨다.
TEST(WorldAttachmentDestroy_UnloadedLevelsLeaveTheirRiders) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    auto level = fixture.world->CreateLevel("Cell");
    REQUIRE(level);
    SpawnParams params;
    params.level = level.Value();
    const ObjectHandle parent = fixture.Spawn(Turned(500.0, 0.0, 0.0), params);
    const ObjectHandle beside = fixture.Spawn(At(1.0, 0.0, 0.0), params);
    const ObjectHandle rider = fixture.Spawn(At(10.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !beside.IsNull() && !rider.IsNull());
    REQUIRE(fixture.Attach(beside, parent) && fixture.Attach(rider, beside));
    const Transform place = fixture.WorldOf(rider);
    REQUIRE(fixture.world->DestroyLevel(level.Value()));
    REQUIRE(fixture.Tick());
    CHECK(fixture.ParentOf(rider).IsNull());
    CHECK(fixture.Kept(rider, place));
    REQUIRE(fixture.world->Shutdown());
}

// 옮기는 통지를 받은 코드가 없어지는 부모에 새로 붙이지 못하고, 아직 옮기지 않은 형제를 떼어도
// 나머지가 모두 자리를 지킨다.
TEST(WorldAttachmentDestroy_CallbacksMayChangeTheHierarchy) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const ObjectHandle parent = fixture.Spawn(Turned(100.0, 0.0, 0.0));
    const ObjectHandle own = fixture.Add(fixture.ActorOf(parent), At(1.0, 0.0, 0.0));
    const ObjectHandle hooked = fixture.Spawn<Actor, HookedScene>(At(10.0, 0.0, 0.0));
    const ObjectHandle sibling = fixture.Spawn(At(20.0, 0.0, 0.0));
    const ObjectHandle last = fixture.Spawn(At(30.0, 0.0, 0.0));
    const ObjectHandle stranger = fixture.Spawn(At(-7.0, 0.0, 0.0));
    REQUIRE(!own.IsNull() && !hooked.IsNull() && !sibling.IsNull() && !last.IsNull() &&
            !stranger.IsNull());
    REQUIRE(fixture.Attach(own, parent) && fixture.Attach(hooked, parent) &&
            fixture.Attach(sibling, parent) && fixture.Attach(last, parent));
    const Transform places[] = {fixture.WorldOf(hooked), fixture.WorldOf(sibling),
                                fixture.WorldOf(last)};
    g_move = MoveHook{};
    g_move.attachChild = stranger;
    g_move.attachParent = own;
    g_move.detachChild = sibling;
    REQUIRE(fixture.world->DestroyActor(fixture.ActorOf(parent)));
    REQUIRE(fixture.Tick());
    CHECK(g_move.updates == 1);
    CHECK(g_move.attachError == ErrorCode::Destroyed);
    CHECK(fixture.ParentOf(stranger).IsNull());
    CHECK(fixture.Kept(stranger, At(-7.0, 0.0, 0.0)));
    CHECK(fixture.Kept(hooked, places[0]) && fixture.Kept(sibling, places[1]) &&
          fixture.Kept(last, places[2]));
    REQUIRE(fixture.world->Shutdown());
}

// 바깥 조상에 붙일 메모리가 없으면 루트로 남고, 그래도 자리를 지킨다. 정리 frame의 할당을 하나씩
// 실패시킨다.
TEST(WorldAttachmentDestroy_NoMemoryLeavesARoot) {
    uint32 attached = 0;
    uint32 rooted = 0;
    // 조상의 자식 목록이 꽉 찬 수를 만나야 붙일 때 메모리를 청한다.
    for (uint32 siblings = 0; siblings < 9; ++siblings) {
        uint64 attempts = 1;
        for (uint64 failed = 0; failed <= attempts; ++failed) {
            Fixture fixture;
            REQUIRE(fixture.valid);
            const ObjectHandle outer = fixture.Spawn(At(100.0, 0.0, 0.0));
            const ObjectHandle parent = fixture.Spawn(At(10.0, 0.0, 0.0));
            const ObjectHandle rider = fixture.Spawn(At(1.0, 0.0, 0.0));
            REQUIRE(!outer.IsNull() && !parent.IsNull() && !rider.IsNull());
            REQUIRE(fixture.Attach(parent, outer) && fixture.Attach(rider, parent));
            for (uint32 index = 0; index < siblings; ++index) {
                const ObjectHandle sibling = fixture.Spawn(At(0.0, 0.0, 0.0));
                REQUIRE(!sibling.IsNull() && fixture.Attach(sibling, outer));
            }

            const Transform place = fixture.WorldOf(rider);
            REQUIRE(fixture.world->DestroyActor(fixture.ActorOf(parent)));
            // 0번은 실패 없이 돌며 할당 수를 센다.
            fixture.failing.FailOnAttempt(failed);
            (void)fixture.Tick();
            if (failed == 0) {
                attempts = fixture.failing.Attempts();
            }

            fixture.failing.DisableFailure();
            const ObjectHandle now = fixture.ParentOf(rider);
            CHECK(now == outer || (now.IsNull() && failed != 0));
            attached += now == outer ? 1u : 0u;
            rooted += now.IsNull() ? 1u : 0u;
            CHECK(fixture.Kept(rider, place));
            REQUIRE(fixture.world->Shutdown());
        }
    }

    CHECK(attached > 0 && rooted > 0);
}

// World를 닫는 동안에도 끝 hook은 제자리를 읽는다. 부모보다 먼저 만든 것과 나중에 만든 것을 두어
// 어느 차례로 없어져도 하나는 부모 뒤에 없어진다.
TEST(WorldAttachmentDestroy_EndingHooksReadTheirPlaceOnShutdown) {
    Fixture fixture;
    REQUIRE(fixture.valid);
    const ObjectHandle first = fixture.Spawn<WatchingActor>(At(10.0, 0.0, 0.0));
    const ObjectHandle parent = fixture.Spawn(Turned(100.0, 0.0, 0.0));
    const ObjectHandle second = fixture.Spawn<WatchingActor>(At(10.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !first.IsNull() && !second.IsNull());
    REQUIRE(fixture.Attach(first, parent) && fixture.Attach(second, parent));
    const Vec3d place = fixture.WorldOf(first).translation;
    CHECK(NearVector(place, Vec3d(100.0, 20.0, 0.0)));
    REQUIRE(fixture.world->Shutdown());
    CHECK(fixture.world->State() == WorldState::Destroyed);
    REQUIRE(g_ending.placeCount == 2);
    CHECK(NearVector(g_ending.places[0], place) && NearVector(g_ending.places[1], place));
}

} // namespace world_attachment_destroy_tests_file
