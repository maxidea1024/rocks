#include <Base/Compiler.h>
#include <EditorBackend/WorldEditing/PrefabPivot.h>

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// prefab으로 만들 Actor의 기준점 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace prefab_pivot_tests_file {

using editor::FindPrefabPivot;
using editor::PrefabPivotKind;

namespace {

constexpr double PivotFrameSeconds = 1.0 / 60.0;
// 비교 허용 오차(cm)다.
constexpr double PivotTolerance = 1.0e-6;

bool NearlyEqual(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= PivotTolerance && math::Abs(a.y - b.y) <= PivotTolerance &&
           math::Abs(a.z - b.z) <= PivotTolerance;
}

// 편집 World 하나다(소멸: World → 등록).
struct PivotFixture {
    PivotFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "PrefabPivot";
        desc.context = {0x505256504956ull, 1u};
        desc.timeStep = {PivotFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~PivotFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    // T 루트 컴포넌트를 가진 Actor를 location에 Spawn한다(T가 null 형식이면 루트 없음).
    template <class T>
    ObjectHandle SpawnWithRoot(const Vec3d& location) noexcept {
        auto spawned = world->SpawnActor<Actor>(SpawnParams{});
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto added = world->AddComponent<T>(actor);
        if (!added) {
            return {};
        }

        auto rooted = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        auto placed =
            world->With<SceneComponent>(added.Value(), [&](SceneComponent& value) noexcept {
                return value.SetRelativeLocation(location);
            });
        return rooted && placed ? actor : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    bool registered = false;
};

} // namespace

// 상자 (100, 0, 0) ± (10, 20, 30)과 그릴 것이 없는 Actor의 자리 (0, 0, 500)을 합친다.
TEST(PrefabPivot_UsesMergedBounds) {
    PivotFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle box = fixture.SpawnWithRoot<BoxComponent>(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle point = fixture.SpawnWithRoot<SceneComponent>(Vec3d(0.0, 0.0, 500.0));
    auto rootless = world.SpawnActor<Actor>(SpawnParams{});
    REQUIRE(!box.IsNull() && !point.IsNull() && rootless);
    auto root = world.With<Actor>(box, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    REQUIRE(world.With<BoxComponent>(root.Value(), [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(10.0, 20.0, 30.0));
    }));
    const ObjectHandle all[] = {box, point, rootless.Value()};
    const auto pivot = [&](Span<const ObjectHandle> actors, PrefabPivotKind kind,
                           ObjectHandle chosen = {}) noexcept {
        return FindPrefabPivot(world, actors, kind, chosen, fixture.allocator);
    };
    auto bottom = pivot(all, PrefabPivotKind::BottomCenter);
    REQUIRE(bottom);
    CHECK(NearlyEqual(bottom.Value(), Vec3d(55.0, 0.0, -30.0)));
    auto center = pivot(all, PrefabPivotKind::Center);
    REQUIRE(center);
    CHECK(NearlyEqual(center.Value(), Vec3d(55.0, 0.0, 235.0)));
    auto chosen = pivot(all, PrefabPivotKind::Actor, point);
    REQUIRE(chosen);
    CHECK(NearlyEqual(chosen.Value(), Vec3d(0.0, 0.0, 500.0)));
    auto origin = pivot(all, PrefabPivotKind::WorldOrigin);
    REQUIRE(origin);
    CHECK(NearlyEqual(origin.Value(), Vec3d::Zero()));

    // 자리가 하나도 없으면 World 원점이다.
    const ObjectHandle onlyRootless[] = {rootless.Value()};
    auto nothing = pivot(onlyRootless, PrefabPivotKind::BottomCenter);
    REQUIRE(nothing);
    CHECK(NearlyEqual(nothing.Value(), Vec3d::Zero()));

    // 고르지 않은 Actor도 기준이 된다. 비었거나 루트가 없으면 거부한다.
    const ObjectHandle onlyBox[] = {box};
    CHECK(pivot(onlyBox, PrefabPivotKind::Actor, point));
    CHECK(pivot(onlyBox, PrefabPivotKind::Actor, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(pivot(all, PrefabPivotKind::Actor, rootless.Value()).Error() ==
          ErrorCode::InvalidArgument);
    const ObjectHandle dead[] = {ObjectHandle{}};
    CHECK(!pivot(dead, PrefabPivotKind::WorldOrigin));
}

} // namespace prefab_pivot_tests_file

#endif
