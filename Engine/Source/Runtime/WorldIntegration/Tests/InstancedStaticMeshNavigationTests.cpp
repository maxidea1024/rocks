// 인스턴스 정적 메시가 navigation system에 보내는 바뀜 알림 시험이다(Docs/Design/Navigation 13.3절
// 표): 바뀐 인스턴스의 앞·뒤 월드 transform, 모두 바뀐 것으로 알리는 때, 보내지 않는 때, 할당 실패.
#include <Base/Compiler.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/EditObjects.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::instanced_static_mesh_navigation_tests_file {

namespace {

// 받은 알림을 적는다. 질의는 쓰지 않는다.
class RecordingNavigation final : public NavigationSystem {
public:
    NavPathResult FindPath(const NavPathQuery&, const NavAgentProperties&) noexcept override {
        return NavPathResult(allocator);
    }

    Result<NavLocation> ProjectPoint(const Vec3d&, const Optional<Vec3d>&,
                                     const NavAgentProperties&,
                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    NavRaycastResult Raycast(const Vec3d&, const Vec3d&, const NavAgentProperties&,
                             const NavQueryFilter*) noexcept override {
        return {};
    }

    Result<NavLocation> RandomReachablePointInRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    Result<NavLocation> RandomPointInNavigableRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    Result<Vec3d> PolyCenter(uint32, NavPolyRef) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    bool LinkEndPoints(uint32, NavPolyRef, Vec3d&, Vec3d&) noexcept override {
        return false;
    }

    Result<Vec3d> ClosestPointOnPoly(uint32, NavPolyRef, const Vec3d&) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    NavPathWatchId WatchPath(const NavPath&, NavPathWatchDelegate,
                             const NavPathQuery*) noexcept override {
        return InvalidNavPathWatchId;
    }

    bool UnwatchPath(NavPathWatchId) noexcept override {
        return false;
    }

    bool SetWatchedPathStart(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    bool SetWatchedPathEnd(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    Result<double> HeuristicScale(const NavAgentProperties&,
                                  const NavQueryFilter*) noexcept override {
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    NavPathRequestId FindPathAsync(const NavPathQuery&, NavPathRequestDelegate,
                                   const NavAgentProperties&) noexcept override {
        return InvalidNavPathRequestId;
    }

    bool AbortFindPathAsync(NavPathRequestId) noexcept override {
        return false;
    }

    void OnNavigationElementChanged(PrimitiveComponent&,
                                    NavElementChange change) noexcept override {
        dataChanges += change == NavElementChange::DataChanged ? 1u : 0u;
    }

    void OnNavigationInstancesChanged(PrimitiveComponent&,
                                      Span<const Transform> transforms) noexcept override {
        ++instanceChanges;
        changed.Clear();
        CHECK(changed.TryAppend(transforms));
    }

    void Clear() noexcept {
        changed.Clear();
        dataChanges = 0;
        instanceChanges = 0;
    }

    // 마지막 알림이 expected 자리들을 이 차례로 실었고 그 밖의 알림이 없었는지다.
    bool GotOnly(Span<const Vec3d> expected) const noexcept {
        if (instanceChanges != 1 || dataChanges != 0 || changed.Size() != expected.Size()) {
            return false;
        }

        for (usize at = 0; at < expected.Size(); ++at) {
            if (!changed[at].translation.Equals(expected[at], 1.0e-6)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    Array<Transform> changed{allocator};
    uint32 dataChanges = 0;
    uint32 instanceChanges = 0;
};

// 컴포넌트의 월드 자리다. 알림이 월드 transform을 싣는지 본다.
const Vec3d Base(1000.0, 0.0, 0.0);

Transform At(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

Vec3d WorldAt(double x) noexcept {
    return Base + Vec3d(x, 0.0, 0.0);
}

// 인스턴스 넷(x = 0, 10, 20, 30)이 있고 navigation이 따라가는 컴포넌트다.
struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator), gate(allocator) {
        if (!RegisterWorldIntegrationTypes(modules)) {
            return;
        }

        WorldDesc desc;
        desc.name = "InstancedNavigation";
        desc.context = {0x49534e00ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, gate, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->SetNavigationSystem(&navigation)) {
            return;
        }

        auto actor = world->SpawnActor<Actor>();
        if (!actor) {
            return;
        }

        auto added = world->AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!added) {
            return;
        }

        component = added.Value();
        const Transform instances[] = {At(0.0), At(10.0), At(20.0), At(30.0)};
        ready = Edit([&](InstancedStaticMeshComponent& value) noexcept {
            value.SetNavigationTrackTag(1);
            return value.IsRegistered() && value.SetRelativeLocation(Base).IsOk() &&
                   value.AddInstances(instances).IsOk();
        });
        navigation.Clear();
    }

    ~Fixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // edit(컴포넌트)의 결과다.
    template <class Fn>
    bool Edit(Fn&& edit) noexcept {
        auto edited = world->With<InstancedStaticMeshComponent>(
            component, [&](InstancedStaticMeshComponent& value) noexcept { return edit(value); });
        return edited && edited.Value();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::NFailAllocator gate;
    RecordingNavigation navigation;
    UniquePtr<World> world;
    ObjectHandle component;
    bool ready = false;
};

} // namespace

TEST(InstancedStaticMeshNavigation_SendsChangedInstances) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    RecordingNavigation& navigation = fixture.navigation;

    // 더함은 새 자리다.
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.AddInstance(At(40.0)).IsOk();
    }));
    const Vec3d added[] = {WorldAt(40.0)};
    CHECK(navigation.GotOnly(added));

    // 여럿을 더해도 알림은 하나다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        const Transform more[] = {At(50.0), At(60.0)};
        return value.AddInstances(more).IsOk();
    }));
    const Vec3d both[] = {WorldAt(50.0), WorldAt(60.0)};
    CHECK(navigation.GotOnly(both));

    // 당기는 지우기는 지운 자리만이다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.RemoveInstance(1).IsOk();
    }));
    const Vec3d removed[] = {WorldAt(10.0)};
    CHECK(navigation.GotOnly(removed));

    // 바꿔 지우기는 지운 자리와 차례가 바뀐 마지막 인스턴스다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        value.SetSupportRemoveAtSwap(true);
        return value.RemoveInstance(0).IsOk();
    }));
    const Vec3d swapped[] = {WorldAt(0.0), WorldAt(60.0)};
    CHECK(navigation.GotOnly(swapped));

    // 마지막 것을 지우면 옮긴 것이 없다. 지금은 60, 20, 30, 40, 50 차례다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.RemoveInstance(4).IsOk();
    }));
    const Vec3d last[] = {WorldAt(50.0)};
    CHECK(navigation.GotOnly(last));

    // 옮김은 앞과 뒤다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.UpdateInstanceTransform(1, At(25.0), false, TeleportMode::None).IsOk();
    }));
    const Vec3d moved[] = {WorldAt(20.0), WorldAt(25.0)};
    CHECK(navigation.GotOnly(moved));

    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        const Transform targets[] = {At(1.0), At(2.0)};
        return value.BatchUpdateInstancesTransforms(2, targets, false, TeleportMode::None).IsOk();
    }));
    const Vec3d batch[] = {WorldAt(30.0), WorldAt(1.0), WorldAt(40.0), WorldAt(2.0)};
    CHECK(navigation.GotOnly(batch));

    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.BatchUpdateInstancesTransform(0, 2, At(5.0), false, TeleportMode::None).IsOk();
    }));
    const Vec3d same[] = {WorldAt(60.0), WorldAt(5.0), WorldAt(25.0), WorldAt(5.0)};
    CHECK(navigation.GotOnly(same));

    // 여럿을 지우면 큰 번호부터 하나의 알림에 싣는다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        const int32 indices[] = {0, 3};
        return value.RemoveInstances(indices).IsOk();
    }));
    const Vec3d several[] = {WorldAt(2.0), WorldAt(5.0), WorldAt(1.0)};
    CHECK(navigation.GotOnly(several));

    // 거부한 호출은 알리지 않는다.
    navigation.Clear();
    CHECK(!fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.RemoveInstance(9).IsOk() ||
               value.UpdateInstanceTransform(9, At(0.0), false, TeleportMode::None).IsOk();
    }));
    CHECK(navigation.instanceChanges == 0u && navigation.dataChanges == 0u);
}

TEST(InstancedStaticMeshNavigation_SendsWholeChanges) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    RecordingNavigation& navigation = fixture.navigation;

    // 1,024곳까지는 자리를 싣고, 넘으면 비운다.
    REQUIRE(fixture.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        Array<Transform> many(fixture.allocator);
        for (int32 at = 0; at < 1024; ++at) {
            if (!many.TryPushBack(At(100.0 + at))) {
                return false;
            }
        }

        return value.AddInstances(many.View()).IsOk();
    }));
    CHECK(navigation.instanceChanges == 1u && navigation.changed.Size() == 1024u);
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.BatchUpdateInstancesTransform(0, 513, At(7.0), false, TeleportMode::None)
            .IsOk();
    }));
    CHECK(navigation.instanceChanges == 1u && navigation.changed.IsEmpty());

    // 통째로 바꾸기, 비우기, 필드 쓰기는 DataChanged다.
    navigation.Clear();
    REQUIRE(fixture.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        InstancedStaticMeshInstances none(fixture.allocator);
        return value.SetInstances(Move(none)).IsOk();
    }));
    CHECK(navigation.instanceChanges == 0u && navigation.dataChanges != 0u);
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.ClearInstances().IsOk();
    }));
    CHECK(navigation.instanceChanges == 0u && navigation.dataChanges != 0u);

    // 따라가지 않는 컴포넌트는 자리를 싣지 않는다. 관여가 바뀌었는지는 받는 쪽이 본다.
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        value.SetNavigationTrackTag(0);
        return value.AddInstance(At(0.0)).IsOk();
    }));
    CHECK(navigation.instanceChanges == 1u && navigation.changed.IsEmpty());

    // 영향을 끈 컴포넌트는 알리지 않는다.
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        value.SetCanEverAffectNavigation(false);
        return true;
    }));
    navigation.Clear();
    REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
        return value.AddInstance(At(0.0)).IsOk() && value.RemoveInstance(0).IsOk();
    }));
    CHECK(navigation.instanceChanges == 0u && navigation.dataChanges == 0u);
}

TEST(InstancedStaticMeshNavigation_AllocationFailureSendsNothing) {
    // 알림 자리를 잡지 못한 호출은 인스턴스를 그대로 두고 알리지 않는다.
    using Change = Result<void> (*)(InstancedStaticMeshComponent&) noexcept;
    const Change changes[] = {
        [](InstancedStaticMeshComponent& value) noexcept {
            const Transform more[] = {At(1.0), At(2.0), At(3.0), At(4.0),
                                      At(5.0), At(6.0), At(7.0), At(8.0)};
            return value.AddInstances(more);
        },
        [](InstancedStaticMeshComponent& value) noexcept {
            const Transform moved[] = {At(1.0), At(2.0), At(3.0), At(4.0), At(5.0),  At(6.0),
                                       At(7.0), At(8.0), At(9.0), At(8.0), At(11.0), At(12.0)};
            return value.BatchUpdateInstancesTransforms(0, moved, false, TeleportMode::None);
        },
        [](InstancedStaticMeshComponent& value) noexcept {
            value.SetSupportRemoveAtSwap(true);
            const int32 indices[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
            return value.RemoveInstances(indices);
        },
    };
    constexpr uint64 MaxAttempts = 64;
    for (const Change change : changes) {
        // 경우마다 새로 만든다. 앞 경우가 키운 알림 자리를 쓰면 예약이 실패하지 않는다.
        Fixture fixture;
        REQUIRE(fixture.ready);
        RecordingNavigation& navigation = fixture.navigation;
        REQUIRE(fixture.Edit([](InstancedStaticMeshComponent& value) noexcept {
            // 따라가지 않는 동안 더하면 알림 자리가 커지지 않는다.
            value.SetNavigationTrackTag(0);
            const Transform more[] = {At(40.0), At(50.0), At(60.0),  At(70.0),
                                      At(80.0), At(90.0), At(100.0), At(110.0)};
            const bool added = value.AddInstances(more).IsOk();
            value.SetNavigationTrackTag(1);
            return added;
        }));
        uint32 failures = 0;
        bool succeeded = false;
        for (uint64 attempt = 1; attempt < MaxAttempts && !succeeded; ++attempt) {
            navigation.Clear();
            REQUIRE(fixture.Edit([&](InstancedStaticMeshComponent& value) noexcept {
                const int32 count = value.GetInstanceCount();
                const Vec3d first = value.GetInstanceTransform(0, false).Value().translation;
                fixture.gate.FailOnAttempt(attempt);
                const Result<void> changed = change(value);
                fixture.gate.DisableFailure();
                succeeded = changed.IsOk();
                if (!succeeded) {
                    ++failures;
                    CHECK(changed.Error() == ErrorCode::OutOfMemory);
                    CHECK(value.GetInstanceCount() == count);
                    CHECK(value.GetInstanceTransform(0, false).Value().translation == first);
                }

                return true;
            }));
            CHECK(navigation.instanceChanges == (succeeded ? 1u : 0u));
        }

        CHECK(succeeded);
        CHECK(failures > 0u);
    }
}

} // namespace rocks::test::instanced_static_mesh_navigation_tests_file
