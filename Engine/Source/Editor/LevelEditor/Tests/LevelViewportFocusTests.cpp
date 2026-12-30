#include "../Private/Viewport/LevelViewportFocus.h"

#include <Base/Compiler.h>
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

// 레벨 viewport 배치 위치·Frame Selected bounds 시험이다(Docs/Design/RocksStrata 37.12절 8 — UE
// GetActorPositionInFrontOfCamera·MoveViewportCamerasToActor): 원근은 카메라 앞 818 cm, 직교는
// 직교 위치. 선택 bounds는 프리미티브 Bounds 합, 프리미티브가 없으면 루트 위치 점, 루트 없음·
// 파괴 대기는 빠지고, 합칠 것이 없으면 빈 Optional이다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_viewport_focus_tests_file {

using editor::EditorViewportCamera;
using editor::EditorViewportType;
using editor::LevelSelectionFocusBox;
using editor::LevelViewportPlacementDistance;
using editor::LevelViewportPlacementLocation;

namespace {

constexpr double FocusFrameSeconds = 1.0 / 60.0;
// 비교 허용 오차(cm)다.
constexpr double FocusTolerance = 1.0e-6;

bool NearlyEqual(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Abs(a.x - b.x) <= FocusTolerance && math::Abs(a.y - b.y) <= FocusTolerance &&
           math::Abs(a.z - b.z) <= FocusTolerance;
}

// 편집 World 하나다(소멸: World → 등록).
struct FocusFixture {
    FocusFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelViewportFocus";
        desc.context = {0x4C5646435553ull, 1u};
        desc.timeStep = {FocusFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~FocusFixture() {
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

TEST(LevelViewportFocus_PlacementInFrontOfPerspectiveCamera) {
    // UE 기본 원근 카메라 (0, 1024, 512), pitch -15·yaw -90: 앞은 (0, -cos15°, -sin15°)다.
    const EditorViewportCamera camera;
    const Vec3d at = LevelViewportPlacementLocation(camera);
    const double cos15 = 0.96592582628906829;
    const double sin15 = 0.25881904510252076;
    const Vec3d expected(0.0, 1024.0 - cos15 * LevelViewportPlacementDistance,
                         512.0 - sin15 * LevelViewportPlacementDistance);
    CHECK(LevelViewportPlacementDistance == 818.0);
    CHECK(math::Abs(at.x - expected.x) <= 1.0e-6);
    CHECK(math::Abs(at.y - expected.y) <= 1.0e-6);
    CHECK(math::Abs(at.z - expected.z) <= 1.0e-6);
}

TEST(LevelViewportFocus_PlacementAtOrthographicCenter) {
    // 직교는 화면 가운데(직교 위치)다 — 원근 위치는 쓰지 않는다.
    EditorViewportCamera camera;
    camera.type = EditorViewportType::Top;
    camera.ortho.location = Vec3d(250.0, -120.0, 40.0);
    CHECK(LevelViewportPlacementLocation(camera) == Vec3d(250.0, -120.0, 40.0));
}

TEST(LevelViewportFocus_SelectionBoxMergesPrimitivesAndRoots) {
    FocusFixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    // 프리미티브 루트: 상자 (100, 0, 0) ± (10, 20, 30).
    const ObjectHandle box = fixture.SpawnWithRoot<BoxComponent>(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!box.IsNull());
    auto boxRoot =
        world.With<Actor>(box, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(boxRoot);
    REQUIRE(world.With<BoxComponent>(boxRoot.Value(), [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(10.0, 20.0, 30.0));
    }));
    // 프리미티브 없는 루트: 위치 점 (0, 0, 500).
    const ObjectHandle point = fixture.SpawnWithRoot<SceneComponent>(Vec3d(0.0, 0.0, 500.0));
    REQUIRE(!point.IsNull());
    // 루트 없음: 빠진다.
    auto rootless = world.SpawnActor<Actor>(SpawnParams{});
    REQUIRE(rootless);
    // 파괴 대기 Actor: 빠진다.
    const ObjectHandle doomed = fixture.SpawnWithRoot<SceneComponent>(Vec3d(-900.0, 0.0, 0.0));
    REQUIRE(!doomed.IsNull());
    REQUIRE(world.DestroyActor(doomed));

    const ObjectHandle onlyBox[] = {box};
    auto single = LevelSelectionFocusBox(world, onlyBox, fixture.allocator);
    REQUIRE(single);
    REQUIRE(single.Value().HasValue());
    CHECK(NearlyEqual(single.Value().Value().Center(), Vec3d(100.0, 0.0, 0.0)));
    CHECK(NearlyEqual(single.Value().Value().HalfExtents(), Vec3d(10.0, 20.0, 30.0)));

    const ObjectHandle all[] = {box, point, rootless.Value(), doomed};
    auto merged = LevelSelectionFocusBox(world, all, fixture.allocator);
    REQUIRE(merged);
    REQUIRE(merged.Value().HasValue());
    CHECK(NearlyEqual(merged.Value().Value().min, Vec3d(0.0, -20.0, -30.0)));
    CHECK(NearlyEqual(merged.Value().Value().max, Vec3d(110.0, 20.0, 500.0)));

    // 컴포넌트를 골랐으면 그 컴포넌트만 본다(47장 47.4절): 프리미티브는 상자, SceneComponent는
    // 위치.
    auto pointRoot =
        world.With<Actor>(point, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(pointRoot);
    const ObjectHandle pickedPoint[] = {point, pointRoot.Value()};
    auto pointBox = LevelSelectionFocusBox(world, pickedPoint, fixture.allocator);
    REQUIRE(pointBox);
    REQUIRE(pointBox.Value().HasValue());
    CHECK(NearlyEqual(pointBox.Value().Value().Center(), Vec3d(0.0, 0.0, 500.0)));
    CHECK(NearlyEqual(pointBox.Value().Value().HalfExtents(), Vec3d(0.0, 0.0, 0.0)));
    const ObjectHandle pickedBox[] = {box, boxRoot.Value()};
    auto primitiveBox = LevelSelectionFocusBox(world, pickedBox, fixture.allocator);
    REQUIRE(primitiveBox);
    REQUIRE(primitiveBox.Value().HasValue());
    CHECK(NearlyEqual(primitiveBox.Value().Value().HalfExtents(), Vec3d(10.0, 20.0, 30.0)));

    // 루트 없는 Actor만, 빈 선택: 맞출 것이 없다.
    const ObjectHandle onlyRootless[] = {rootless.Value()};
    auto nothing = LevelSelectionFocusBox(world, onlyRootless, fixture.allocator);
    REQUIRE(nothing);
    CHECK(!nothing.Value().HasValue());
    auto empty = LevelSelectionFocusBox(world, {}, fixture.allocator);
    REQUIRE(empty);
    CHECK(!empty.Value().HasValue());
}

} // namespace level_viewport_focus_tests_file

#endif
