// nav 관여·modifier 컴포넌트 시험이다(Docs/Design/EngineRuntime 42.4.1·42.4.2절, Navigation 2.7절):
// 주인 body 원소 상자·failsafe 상자, area·바꾸기 규칙, 주인 root 변환·주인 Primitive 따라가기,
// 한 프레임 묶기, 관여 끄기·파괴, 갱신 방식별 규칙, agent 높이 포함 칠하기, 변환 사건. spline
// modifier(42.4.3절)의 관 칠하기·닫힌 loop·spline 찾기·따라가기·LOD·퇴화 조각도 여기다.
#include "../Private/NavDebugConfig.h"

#include <Base/NumericLimits.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavMeshBuilder.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavModifierCollectContext.h>
#include <Navigation/NavModifierComponent.generated.h>
#include <Navigation/NavModifierComponent.h>
#include <Navigation/NavRelevantComponent.generated.h>
#include <Navigation/NavRelevantComponent.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/SplineNavModifierComponent.generated.h>
#include <Navigation/SplineNavModifierComponent.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <Platform/PlatformMath.h>
#include <World/SceneComponent.generated.h>
#include <World/Spline/SplineComponent.generated.h>
#include <World/Spline/SplineComponent.h>
#include <World/SceneComponent.h>
#include <World/ScopedMovementUpdate.h>
#include <World/World.h>
#include <string.h>

namespace rocks::test::nav_modifier_component_tests_file {

namespace {

constexpr double FloorHalf = 1200.0;       // cm(바닥 반 크기)
constexpr double SlabHalfZ = 10.0;         // cm(윗면 z = 0)
const Vec3d VolumeScale(15.0, 15.0, 3.0);  // 기본 반 크기 100 → 3000 × 3000 × 600
const Vec3d OwnerHalf(60.0, 60.0, 50.0);   // cm(주인 상자)
constexpr double Left = -700.0;            // cm(왼쪽 자리 x)
constexpr double Right = 700.0;            // cm(오른쪽 자리 x)
constexpr double Clear = 0.0;              // cm(늘 걸을 수 있는 가운데 x)
constexpr double TickSeconds = 1.0 / 60.0; // 초
constexpr int MaxSettleTicks = 64;
// 바닥 위 agent 높이(144) 안에 뜬 failsafe 상자다(z 140–160).
constexpr double FloatingZ = 150.0;
const Vec3d FloatingExtent(100.0, 100.0, 10.0);
// spline 관 단면(cm — 반 폭 150)이다.
constexpr double SplineStrokeWidth = 300.0;
constexpr double SplineStrokeHeight = 400.0;
// 관 밖 확인 거리(cm)다.
constexpr double SplineAside = 500.0;
// 직선 spline 끝 x(cm)다.
constexpr double SplineEnd = 900.0;

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
// 과대 dirty 영역 Warning 문턱을 modifier 상자보다 작게 둔 Dynamic이다(정리 중 해제 관문 시험).
constexpr const char* SmallDirtyWarningLayer =
    R"({ "Navigation": { "runtimeGeneration": "Dynamic", "dirtyAreaWarningSizeThreshold": 1 } })";
constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";
// 키가 다른 agent 둘이다(바닥 위 140–160 cm 상자는 큰 agent 높이 안에만 든다).
constexpr const char* TwoHeightsLayer = R"({
  "Navigation": {
    "runtimeGeneration": "Dynamic",
    "supportedAgents": [
      { "name": "Short", "agent": { "radius": 34, "height": 100 } },
      { "name": "Tall", "agent": { "radius": 34, "height": 200 } }
    ]
  }
})";

// link 주인 값 바뀜 시험이 link 끝점을 옮기는 거리(cm)다.
constexpr double LinkShift = 50.0;
// convex 원소 위치 시험의 좌표 허용 오차(cm)다(90° 회전의 반올림).
constexpr double ConvexPositionTolerance = 1e-6;

class NavModifierTestActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavModifierTestActor, Actor, 0x6e61766d6f646163ull, 0x51d7a3c20e9b4f18ull)

public:
    explicit NavModifierTestActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 첫 수집만 OutOfMemory로 실패하는 modifier다(수집 할당 실패 → 다음 Tick 전체 다시 짓기 시험 —
// Navigation 2.7.1절).
class NavFlakyModifierComponent final : public NavModifierComponent {
    ROCKS_NATIVE_TYPE(NavFlakyModifierComponent, NavModifierComponent, 0x6e6176666c616b79ull,
                      0x5be0c4a2917d3f6eull)

public:
    explicit NavFlakyModifierComponent(Allocator& allocator) noexcept
        : NavModifierComponent(allocator) {
    }

    Result<void> AppendNavigationModifiers(const NavModifierCollectContext& context,
                                           NavGeometry& out) const noexcept override {
        ++calls;
        if (failNext) {
            failNext = false;
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return NavModifierComponent::AppendNavigationModifiers(context, out);
    }

    mutable bool failNext = true;
    mutable uint32 calls = 0;
};

// 정리 hook에서 다른 Actor를 파괴하는 Actor다(게임을 끝내는 중 해제 시험 — 42.12절).
class NavDestroyerActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavDestroyerActor, Actor, 0x6e61766465737472ull, 0x9a24c6e1b07d3f58ull)

public:
    explicit NavDestroyerActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    void OnDestroy(EndPlayReason) noexcept override {
        // 파괴 전 살아 있는 modifier를 새로 고친다(바뀜 통지 — 게임을 끝내는 중 관문에 닿는다).
        if (!refresh.IsNull()) {
            (void)GetWorld().With<NavModifierComponent>(
                refresh,
                [](NavModifierComponent& value) noexcept { value.RefreshNavigationModifiers(); });
        }

        if (!target.IsNull()) {
            const bool destroyed = GetWorld().DestroyActor(target).IsOk();
            if (destroyedOut != nullptr) {
                *destroyedOut = destroyed;
            }
        }
    }

    ObjectHandle target;
    ObjectHandle refresh;
    // 정리 hook의 파괴 결과를 받을 시험 쪽 칸이다(Actor는 정리 뒤 사라진다).
    bool* destroyedOut = nullptr;
};

// body 형상을 늘 거부하는 상자다(주인 Primitive 하나의 실패 격리 시험 — 42.13절 M-2).
class NavFailingBodyComponent final : public BoxComponent {
    ROCKS_NATIVE_TYPE(NavFailingBodyComponent, BoxComponent, 0x6e61766661696c62ull,
                      0x0c7e2a91d35b48f6ull)

public:
    explicit NavFailingBodyComponent(Allocator& allocator) noexcept : BoxComponent(allocator) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry&) const noexcept override {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

// 원소 하나가 원점에서 떨어진 convex인 상자다(원소 center·rotation과 점 AABB 중심을 모두 옮기는지
// — 42.4.2절, 차이 7). 점은 x 0–20·y ±5·z ±3(AABB 중심 (10, 0, 0)), 원소 center (40, 0, 0)·yaw
// 90°다.
class NavConvexBodyComponent final : public BoxComponent {
    ROCKS_NATIVE_TYPE(NavConvexBodyComponent, BoxComponent, 0x6e6176636f6e7662ull,
                      0x3f81c2d7a64e5b09ull)

public:
    explicit NavConvexBodyComponent(Allocator& allocator) noexcept : BoxComponent(allocator) {
    }

    Result<void> BuildBodyGeometry(BodyGeometry& out) const noexcept override {
        auto points =
            SharedPtr<ConvexHullPoints>::TryMake(NavigationAllocator(), NavigationAllocator());
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        const double xs[] = {0.0, 20.0};
        const double ys[] = {-5.0, 5.0};
        const double zs[] = {-3.0, 3.0};
        for (const double x : xs) {
            for (const double y : ys) {
                for (const double z : zs) {
                    if (auto appended = points.Value()->points.TryPushBack(Vec3d(x, y, z));
                        !appended) {
                        return appended;
                    }
                }
            }
        }

        BodyShapeElement element = BodyShapeElement::Convex(Move(points.Value()));
        element.center = Vec3d(40.0, 0.0, 0.0);
        element.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
        return out.Add(element);
    }
};

bool Contains(StringView text, const char* needle) noexcept {
    const usize length = strlen(needle);
    if (length > text.ByteCount()) {
        return false;
    }

    for (usize i = 0; i + length <= text.ByteCount(); ++i) {
        if (memcmp(text.Data() + i, needle, length) == 0) {
            return true;
        }
    }

    return false;
}

// 이 문구가 든 level 로그 수다.
class LogCounter final : public RuntimeLogSink {
public:
    LogCounter(LogLevel level, const char* needle) noexcept : level_(level), needle_(needle) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == level_ && Contains(event.message, needle_)) {
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;

private:
    LogLevel level_;
    const char* needle_;
};

LogSystemConfig ManualLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

// 바닥 하나·경계 volume 하나의 navigation 장면이다. layer가 비면 Static이다.
struct ModifierScene {
    explicit ModifierScene(StringView layer = StringView(DynamicLayer),
                           WorldKind kind = WorldKind::Game, const char* needle = "",
                           LogLevel level = LogLevel::Warning) noexcept
        : counter(level, needle), logs(logAllocator, ManualLogs()), types(allocator),
          modules(types, allocator) {
        ready = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavModifierTestActor>(types);
            auto failing = RegisterNativeClass<NavFailingBodyComponent>(types);
            auto convex = RegisterNativeClass<NavConvexBodyComponent>(types);
            auto destroyer = RegisterNativeClass<NavDestroyerActor>(types);
            auto flaky = RegisterNativeClass<NavFlakyModifierComponent>(types);
            registered =
                token.IsOk() && failing.IsOk() && convex.IsOk() && destroyer.IsOk() && flaky.IsOk();
            if (flaky) {
                flakyToken = flaky.Value();
            }

            if (destroyer) {
                destroyerToken = destroyer.Value();
            }

            if (convex) {
                convexToken = convex.Value();
            }

            if (token) {
                actorToken = token.Value();
            }

            if (failing) {
                failingToken = failing.Value();
            }
        }

        rocks::config::ConfigContext& context = settings.Context();
        if (!layer.IsEmpty()) {
            ready = ready && registered && RegisterWorldTypes(settings.registration).IsOk() &&
                    RegisterNavigationTypes(settings.registration).IsOk() &&
                    context.RegisterSettings<NavigationSettings>().IsOk() &&
                    navigation::RegisterNavDebugConfig(context).IsOk() &&
                    context
                        .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                      "<engine>", layer)
                        .IsOk() &&
                    context.Sync().IsOk();
        }

        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavModifierComponent";
        desc.context = {0x4e4d4f44ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = layer.IsEmpty() ? nullptr : &context;
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }

        ready =
            ready && registered && world && world->Initialize().IsOk() && Navigation() != nullptr;
    }

    ~ModifierScene() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(flakyToken).IsOk());
            CHECK(types.Unregister(destroyerToken).IsOk());
            CHECK(types.Unregister(convexToken).IsOk());
            CHECK(types.Unregister(failingToken).IsOk());
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    NavigationWorldSubsystem* Navigation() noexcept {
        return world ? world->GetSubsystem<NavigationWorldSubsystem>() : nullptr;
    }

    uint32 Logged() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    // 바닥과 경계 volume이다.
    bool AddFloorAndBounds() noexcept {
        auto floor = world->SpawnActor<NavModifierTestActor>();
        if (!floor) {
            return false;
        }

        auto box = world->AddComponent<BoxComponent>(floor.Value());
        if (!box) {
            return false;
        }

        auto placed = world->With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
            return value.SetBoxExtent(Vec3d(FloorHalf, FloorHalf, SlabHalfZ)).IsOk() &&
                   value.SetRelativeLocation(Vec3d(0.0, 0.0, -SlabHalfZ)).IsOk();
        });
        auto volume = world->SpawnActor<NavMeshBoundsVolume>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), VolumeScale)));
        return placed && placed.Value() && volume.IsOk();
    }

    // location에 주인 Actor를 둔다. withBox면 root가 반 크기 OwnerHalf 상자(형상)이고 아니면 일반
    // SceneComponent다. modifier(NavModifierComponent)를 out에 돌려준다.
    ObjectHandle AddOwner(const Vec3d& location, bool withBox, ObjectHandle& modifier) noexcept {
        auto actor = world->SpawnActor<NavModifierTestActor>();
        if (!actor) {
            return {};
        }

        Result<ObjectHandle> root = withBox ? world->AddComponent<BoxComponent>(actor.Value())
                                            : world->AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        auto rooted = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value()).IsOk();
        });
        if (!rooted || !rooted.Value()) {
            return {};
        }

        if (withBox) {
            auto sized = world->With<BoxComponent>(root.Value(), [](BoxComponent& value) noexcept {
                return value.SetBoxExtent(OwnerHalf).IsOk();
            });
            if (!sized || !sized.Value()) {
                return {};
            }
        }

        auto moved = world->With<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location).IsOk();
        });
        auto added = world->AddComponent<NavModifierComponent>(actor.Value());
        if (!moved || !moved.Value() || !added) {
            return {};
        }

        modifier = added.Value();
        return root.Value();
    }

    // root가 spline(local 점 points, 닫힘 closed)인 주인 Actor를 location에 둔다. spline modifier
    // (area Null, 단면 SplineStrokeWidth × SplineStrokeHeight)를 modifier에 돌려주고 spline을
    // 돌려준다.
    ObjectHandle AddSplineOwner(const Vec3d& location, Span<const Vec3d> points, bool closed,
                                ObjectHandle& modifier) noexcept {
        auto actor = world->SpawnActor<NavModifierTestActor>();
        if (!actor) {
            return {};
        }

        auto spline = world->AddComponent<SplineComponent>(actor.Value());
        if (!spline) {
            return {};
        }

        auto rooted = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(spline.Value()).IsOk();
        });
        auto shaped =
            world->With<SplineComponent>(spline.Value(), [&](SplineComponent& value) noexcept {
                value.SetClosedLoop(closed, false);
                return value.SetRelativeLocation(location).IsOk() &&
                       value.SetSplinePoints(points, SplineCoordinateSpace::Local).IsOk();
            });
        auto added = world->AddComponent<SplineNavModifierComponent>(actor.Value());
        if (!rooted || !rooted.Value() || !shaped || !shaped.Value() || !added) {
            return {};
        }

        auto stroked = world->With<SplineNavModifierComponent>(
            added.Value(), [](SplineNavModifierComponent& value) noexcept {
                return value.SetStrokeSize(SplineStrokeWidth, SplineStrokeHeight).IsOk();
            });
        if (!stroked || !stroked.Value()) {
            return {};
        }

        modifier = added.Value();
        return spline.Value();
    }

    template <class Function>
    auto OnSpline(ObjectHandle modifier, Function&& function) noexcept {
        return world->With<SplineNavModifierComponent>(modifier, Forward<Function>(function));
    }

    template <class Function>
    auto WithSpline(ObjectHandle spline, Function&& function) noexcept {
        return world->With<SplineComponent>(spline, Forward<Function>(function));
    }

    // spline modifier를 바로 모은다(수집 Warning 표 없음). 모은 modifier 수다(실패면 오류).
    Result<usize> CollectSpline(ObjectHandle modifier) noexcept {
        NavigationWorldSubsystem& navigation = *Navigation();
        const PhysicsSettings physics;
        NavGeometry geometry;
        auto appended = OnSpline(modifier, [&](SplineNavModifierComponent& value) noexcept {
            const NavModifierCollectContext context{*world, navigation.Areas(), physics};
            return value.AppendNavigationModifiers(context, geometry);
        });
        if (!appended) {
            return Result<usize>::Failure(appended.Error());
        }

        return Result<usize>::Success(geometry.modifiers.Size());
    }

    template <class Function>
    auto On(ObjectHandle modifier, Function&& function) noexcept {
        return world->With<NavModifierComponent>(modifier, Forward<Function>(function));
    }

    bool MoveRoot(ObjectHandle root, const Vec3d& location) noexcept {
        auto moved = world->With<SceneComponent>(root, [&](SceneComponent& value) noexcept {
            return value.SetRelativeLocation(location).IsOk();
        });
        return moved && moved.Value();
    }

    // 대기 tile이 빌 때까지 Tick한다(적어도 한 번).
    bool Settle() noexcept {
        NavigationWorldSubsystem& navigation = *Navigation();
        for (int i = 0; i < MaxSettleTicks; ++i) {
            if (!world->Tick(TickSeconds)) {
                return false;
            }

            // 파괴 요청은 그 프레임 정리 단계에서 등록을 풀고 dirty는 다음 Tick에 tile이 된다 —
            // 적어도 두 번 Tick한다.
            if (i > 0 && navigation.PendingTileCount() == 0u &&
                navigation.PendingNavRelevantCount() == 0u) {
                return true;
            }
        }

        return false;
    }

    // x 자리 바닥 위 점 아래 poly area다(투영 실패 — 구멍이면 -1).
    int AreaAt(double x) noexcept {
        return AreaAtXY(x, 0.0);
    }

    // (x, y) 자리 바닥 위 점 아래 poly area다(구멍이면 -1).
    int AreaAtXY(double x, double y) noexcept {
        NavMesh& navMesh = Navigation()->AgentNavMesh(0);
        Result<NavLocation> projected = navMesh.ProjectPoint(Vec3d(x, y, 0.0));
        if (!projected) {
            return -1;
        }

        Result<uint8> area = navMesh.PolyArea(projected.Value().polyRef);
        return area ? static_cast<int>(area.Value()) : -1;
    }

    // 지금 navmesh tile byte가 지금 World 전체 빌드와 같은지다(증분 = 전체).
    bool MatchesFullBuild() noexcept {
        NavigationWorldSubsystem& navigation = *Navigation();
        SystemAllocator data;
        Array<Box<double>> bounds(data);
        NavGeometry geometry;
        if (!CollectNavBounds(*world, bounds) ||
            !CollectNavGeometry(*world, PhysicsSettings{}, navigation.Areas(), geometry)) {
            return false;
        }

        const NavAgentConfig& agent = navigation.AgentConfig(0);
        Result<NavMesh> full = NavMeshBuilder::Build(geometry, bounds.View(), agent.agent,
                                                     agent.generation, navigation.Areas());
        Array<uint8> expected(data);
        Array<uint8> actual(data);
        if (!full || !navigation::AppendTileBytes(full.Value(), expected) ||
            !navigation::AppendTileBytes(navigation.AgentNavMesh(0), actual) ||
            expected.Size() != actual.Size()) {
            return false;
        }

        return memcmp(expected.Data(), actual.Data(), expected.Size()) == 0;
    }

    LogCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed{logs};
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    TypeRegistrationToken failingToken{};
    TypeRegistrationToken convexToken{};
    TypeRegistrationToken destroyerToken{};
    TypeRegistrationToken flakyToken{};
    bool registered = false;
    bool ready = false;
    rocks::test::config::ConfigFixture settings;
    WorldSubsystemType subsystemTypes[1];
    UniquePtr<World> world;
};

constexpr int HoleArea = -1;
constexpr int DefaultArea = static_cast<int>(NavAreaDefault);

} // namespace

// 42.4.2절: 주인 상자 둘레를 Null로 칠하고(구멍), 상자 root를 옮기면 따라간다. 증분 tile = 전체.
TEST(NavModifierComponent_HoleFollowsOwnerBox) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.AreaAt(Clear) == DefaultArea);
    CHECK(scene.MatchesFullBuild());

    REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 50.0)));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.2절: 원소 없는 주인(일반 SceneComponent root)은 failsafe 상자다. root는 navigation 입력이
// 아니어도 변환 사건으로 따라간다(Navigation 2.7.3절). 한 프레임 여러 이동은 수집 한 번이다(ND57).
TEST(NavModifierComponent_FailsafeFollowsPlainRoot) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAt(Left) == HoleArea);

    const uint64 collected = navigation.NavRelevantCollectCount();
    REQUIRE(scene.MoveRoot(root, Vec3d(Clear, 300.0, 0.0)));
    REQUIRE(scene.MoveRoot(root, Vec3d(Clear, -300.0, 0.0)));
    REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 0.0)));
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.world->Tick(TickSeconds));
    CHECK(navigation.NavRelevantCollectCount() == collected + 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.1·42.4.2절: area Obstacle, 관여 끄기·켜기, RefreshNavigationModifiers 여러 번은 한 번,
// component 파괴 → 지워짐.
TEST(NavModifierComponent_AreaRelevancyAndDestroy) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier).IsNull());
    auto obstacle = scene.settings.names.TryIntern(NavAreaObstacleName);
    REQUIRE(obstacle);
    REQUIRE(scene.On(
        modifier, [&](NavModifierComponent& value) noexcept { value.SetArea(obstacle.Value()); }));
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAt(Left) == static_cast<int>(NavAreaObstacle));

    REQUIRE(scene.On(modifier, [](NavModifierComponent& value) noexcept {
        value.SetNavigationRelevancy(false);
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);

    const uint64 collected = navigation.NavRelevantCollectCount();
    REQUIRE(scene.On(modifier, [](NavModifierComponent& value) noexcept {
        value.SetNavigationRelevancy(true);
        value.RefreshNavigationModifiers();
        value.RefreshNavigationModifiers();
    }));
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() == collected + 1u);
    CHECK(scene.AreaAt(Left) == static_cast<int>(NavAreaObstacle));

    REQUIRE(scene.world->DestroyComponent(modifier));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
}

// Navigation 2.7.1절: 같은 프레임 등록 → 해제는 대기·수집이 없다.
TEST(NavModifierComponent_RegisterThenDestroySameFrame) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    const uint64 collected = navigation.NavRelevantCollectCount();
    ObjectHandle modifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier).IsNull());
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.world->DestroyComponent(modifier));
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() == collected);
    CHECK(scene.AreaAt(Left) == DefaultArea);
}

// 42.4.2절: 모르는 area 이름·Null 바꾸기는 Warning 한 번 뒤 그 컴포넌트를 빼고 다른 컴포넌트는
// 칠한다. Default·바꾸기 없음은 아무것도 칠하지 않는다.
TEST(NavModifierComponent_RejectedAreasLeftOut) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "nav relevant component");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle unknown;
    ObjectHandle replacesNull;
    ObjectHandle defaultArea;
    ObjectHandle hole;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, unknown).IsNull());
    REQUIRE(!scene.AddOwner(Vec3d(Right, 0.0, 0.0), false, replacesNull).IsNull());
    REQUIRE(!scene.AddOwner(Vec3d(Clear, 700.0, 0.0), false, defaultArea).IsNull());
    REQUIRE(!scene.AddOwner(Vec3d(Clear, -700.0, 0.0), false, hole).IsNull());
    auto missing = scene.settings.names.TryIntern("NoSuchArea");
    auto nullName = scene.settings.names.TryIntern(NavAreaNullName);
    auto defaultName = scene.settings.names.TryIntern(NavAreaDefaultName);
    REQUIRE(missing);
    REQUIRE(nullName);
    REQUIRE(defaultName);
    REQUIRE(scene.On(
        unknown, [&](NavModifierComponent& value) noexcept { value.SetArea(missing.Value()); }));
    REQUIRE(scene.On(replacesNull, [&](NavModifierComponent& value) noexcept {
        value.SetAreaToReplace(nullName.Value());
    }));
    REQUIRE(scene.On(defaultArea, [&](NavModifierComponent& value) noexcept {
        value.SetArea(defaultName.Value());
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == DefaultArea);
    NavMesh& navMesh = scene.Navigation()->AgentNavMesh(0);
    Result<NavLocation> top = navMesh.ProjectPoint(Vec3d(Clear, 700.0, 0.0));
    CHECK(top.IsOk());
    Result<NavLocation> bottom = navMesh.ProjectPoint(Vec3d(Clear, -700.0, 0.0));
    CHECK(!bottom.IsOk());
    CHECK(scene.Logged() == 2u);
    // 다시 모아도 같은 대상은 다시 알리지 않는다(대상마다 한 번).
    REQUIRE(scene.On(
        unknown, [](NavModifierComponent& value) noexcept { value.RefreshNavigationModifiers(); }));
    REQUIRE(scene.Settle());
    CHECK(scene.Logged() == 2u);
}

// Navigation 2.7.2절: 바닥 위 agent 높이 안에 뜬 상자는 includeAgentHeight면 바닥을 칠하고 아니면
// 칠하지 않는다.
TEST(NavModifierComponent_IncludeAgentHeight) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle withHeight;
    ObjectHandle withoutHeight;
    const ObjectHandle floating = scene.AddOwner(Vec3d(Left, 0.0, FloatingZ), false, withHeight);
    REQUIRE(!floating.IsNull());
    REQUIRE(!scene.AddOwner(Vec3d(Right, 0.0, FloatingZ), false, withoutHeight).IsNull());
    REQUIRE(scene.On(withHeight, [](NavModifierComponent& value) noexcept {
        value.failsafeExtent = FloatingExtent;
    }));
    REQUIRE(scene.On(withoutHeight, [](NavModifierComponent& value) noexcept {
        value.failsafeExtent = FloatingExtent;
        value.includeAgentHeight = false;
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.AreaAt(Right) == DefaultArea);
    CHECK(scene.MatchesFullBuild());

    // 떠 있는 상자를 옮기면 바닥 구멍이 따라간다(dirty 영역 UseAgentHeight).
    REQUIRE(scene.MoveRoot(floating, Vec3d(Clear, 700.0, FloatingZ)));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    NavMesh& navMesh = scene.Navigation()->AgentNavMesh(0);
    CHECK(!navMesh.ProjectPoint(Vec3d(Clear, 700.0, 0.0)).IsOk());
    CHECK(scene.MatchesFullBuild());
}

// 42.4.2절: 주인 상자 크기 바뀜(DataChanged)도 따른다(Navigation ND58).
TEST(NavModifierComponent_FollowsOwnerPrimitiveData) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->BeginPlay());
    constexpr double Widened = 300.0;
    CHECK(scene.AreaAt(Left + 250.0) == DefaultArea);
    REQUIRE(scene.world->With<BoxComponent>(root, [](BoxComponent& value) noexcept {
        return value.SetBoxExtent(Vec3d(Widened, OwnerHalf.y, OwnerHalf.z)).IsOk();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left + 250.0) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// Navigation 2.7.1절: DynamicModifiersOnly도 modifier 이동을 따른다. Static은 처음 빌드에만 들고
// 빌드 뒤 바뀜은 Info 한 번이다.
TEST(NavModifierComponent_GenerationModes) {
    {
        ModifierScene scene{StringView(ModifiersOnlyLayer)};
        REQUIRE(scene.ready);
        REQUIRE(scene.AddFloorAndBounds());
        ObjectHandle modifier;
        const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier);
        REQUIRE(!root.IsNull());
        REQUIRE(scene.world->BeginPlay());
        CHECK(scene.AreaAt(Left) == HoleArea);
        REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 0.0)));
        REQUIRE(scene.Settle());
        CHECK(scene.AreaAt(Left) == DefaultArea);
        CHECK(scene.AreaAt(Right) == HoleArea);
    }
    {
        ModifierScene scene(StringView(), WorldKind::Game, "runtimeGeneration is Static",
                            LogLevel::Info);
        REQUIRE(scene.ready);
        REQUIRE(scene.AddFloorAndBounds());
        ObjectHandle modifier;
        const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier);
        REQUIRE(!root.IsNull());
        REQUIRE(scene.world->BeginPlay());
        NavigationWorldSubsystem& navigation = *scene.Navigation();
        CHECK(scene.AreaAt(Left) == HoleArea);
        REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 0.0)));
        CHECK(navigation.PendingNavRelevantCount() == 0u);
        REQUIRE(scene.world->Tick(TickSeconds));
        CHECK(scene.AreaAt(Left) == HoleArea);
        CHECK(scene.Logged() == 1u);
    }
}

// 42.4.2절 원소 규칙: 캡슐은 (R, R, 원통 길이) — 반구만인 캡슐은 높이 0, 돌린 주인은 Convex,
// 축 정렬 회전은 AABB다.
TEST(NavModifierComponent_ElementBoxes) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto capsule = scene.world->AddComponent<CapsuleComponent>(actor.Value());
    auto modifier = scene.world->AddComponent<NavModifierComponent>(actor.Value());
    REQUIRE(capsule);
    REQUIRE(modifier);
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(capsule.Value()).IsOk();
    }));
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    const PhysicsSettings physics;
    auto collect = [&](NavGeometry& geometry) noexcept {
        auto appended = scene.On(modifier.Value(), [&](NavModifierComponent& value) noexcept {
            const NavModifierCollectContext context{*scene.world, navigation.Areas(), physics};
            return value.AppendNavigationModifiers(context, geometry);
        });
        return appended.IsOk();
    };
    auto setCapsule = [&](float radius, float halfHeight) noexcept {
        auto set = scene.world->With<CapsuleComponent>(
            capsule.Value(), [&](CapsuleComponent& value) noexcept {
                return value.SetCapsuleSize(radius, halfHeight).IsOk();
            });
        return set && set.Value();
    };

    REQUIRE(setCapsule(30.0f, 80.0f));
    NavGeometry tall;
    REQUIRE(collect(tall));
    REQUIRE(tall.modifiers.Size() == 1u);
    CHECK(tall.modifiers[0].shape == NavAreaShape::Box);
    CHECK(tall.modifiers[0].includeAgentHeight);
    CHECK(tall.modifiers[0].area == NavAreaNull);
    CHECK(tall.modifiers[0].bounds.min.z == -100.0);
    CHECK(tall.modifiers[0].bounds.max.z == 100.0);
    CHECK(tall.modifiers[0].bounds.max.x == 30.0);

    REQUIRE(setCapsule(30.0f, 30.0f));
    NavGeometry round;
    REQUIRE(collect(round));
    REQUIRE(round.modifiers.Size() == 1u);
    CHECK(round.modifiers[0].bounds.min.z == 0.0);
    CHECK(round.modifiers[0].bounds.max.z == 0.0);

    REQUIRE(
        scene.world->With<CapsuleComponent>(capsule.Value(), [](CapsuleComponent& value) noexcept {
            return value.SetRelativeRotation(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()).IsOk();
        }));
    NavGeometry turned;
    REQUIRE(collect(turned));
    REQUIRE(turned.modifiers.Size() == 1u);
    CHECK(turned.modifiers[0].shape == NavAreaShape::Convex);
}

// 42.4.2절(차이 7): convex 원소의 상자는 원소 center·rotation과 점 AABB 중심을 모두 옮긴다 — 중심
// center + rotation · (10, 0, 0) = (40, 10, 0), yaw 90°라 축 정렬 AABB 반크기 (5, 10, 3)이다. UE는
// 원소 위치를 빼먹는다.
TEST(NavModifierComponent_ConvexElementPosition) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto convex = scene.world->AddComponent<NavConvexBodyComponent>(actor.Value());
    auto modifier = scene.world->AddComponent<NavModifierComponent>(actor.Value());
    REQUIRE(convex);
    REQUIRE(modifier);
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(convex.Value()).IsOk();
    }));
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    const PhysicsSettings physics;
    NavGeometry geometry;
    auto appended = scene.On(modifier.Value(), [&](NavModifierComponent& value) noexcept {
        const NavModifierCollectContext context{*scene.world, navigation.Areas(), physics};
        return value.AppendNavigationModifiers(context, geometry);
    });
    REQUIRE(appended.IsOk());
    REQUIRE(geometry.modifiers.Size() == 1u);
    CHECK(geometry.modifiers[0].shape == NavAreaShape::Box);
    const Box<double>& bounds = geometry.modifiers[0].bounds;
    auto isNear = [](double value, double expected) noexcept {
        return math::Abs(value - expected) <= ConvexPositionTolerance;
    };
    CHECK(isNear(bounds.min.x, 35.0));
    CHECK(isNear(bounds.max.x, 45.0));
    CHECK(isNear(bounds.min.y, 0.0));
    CHECK(isNear(bounds.max.y, 20.0));
    CHECK(isNear(bounds.min.z, -3.0));
    CHECK(isNear(bounds.max.z, 3.0));
}

// Navigation 2.7.3절: transformUpdated는 루트와 자손이 각자 낸다.
TEST(NavModifierComponent_TransformUpdatedEvent) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto root = scene.world->AddComponent<SceneComponent>(actor.Value());
    auto child = scene.world->AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    REQUIRE(child);
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    }));
    REQUIRE(scene.world->With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(root.Value()).IsOk();
    }));
    uint32 rootEvents = 0;
    uint32 childEvents = 0;
    ObjectHandle seen;
    auto subscribe = [&](ObjectHandle component, uint32& count) noexcept {
        auto added =
            scene.world->With<SceneComponent>(component, [&](SceneComponent& value) noexcept {
                return value.transformUpdated.TryAddLambda(
                    [&count, &seen](WeakObjectRef<SceneComponent> moved) noexcept {
                        ++count;
                        seen = moved.Handle();
                    });
            });
        return added.IsOk();
    };
    REQUIRE(subscribe(root.Value(), rootEvents));
    REQUIRE(subscribe(child.Value(), childEvents));
    REQUIRE(scene.MoveRoot(root.Value(), Vec3d(100.0, 0.0, 0.0)));
    CHECK(rootEvents == 1u);
    CHECK(childEvents == 1u);
    REQUIRE(scene.MoveRoot(child.Value(), Vec3d(0.0, 50.0, 0.0)));
    CHECK(rootEvents == 1u);
    CHECK(childEvents == 2u);
    CHECK(seen == child.Value());
}

// 42.13절 M-1: modifier가 먼저 붙고 root가 나중에 정해져도(색인 채우기 전) 첫 빌드 뒤 root 이동을
// 따른다.
TEST(NavModifierComponent_RootSetAfterModifier) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto modifier = scene.world->AddComponent<NavModifierComponent>(actor.Value());
    auto root = scene.world->AddComponent<SceneComponent>(actor.Value());
    REQUIRE(modifier);
    REQUIRE(root);
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    }));
    REQUIRE(scene.MoveRoot(root.Value(), Vec3d(Left, 0.0, 0.0)));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    REQUIRE(scene.MoveRoot(root.Value(), Vec3d(Right, 0.0, 0.0)));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == HoleArea);
}

// 42.13절 M-2: 주인 Primitive 하나의 형상 실패는 그것만 건너뛰고(Warning 한 번) 다른 Primitive의
// 상자는 남는다.
TEST(NavModifierComponent_FailingPrimitiveIsolated) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "skipped a collision element");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    auto owner = scene.world->With<Component>(
        modifier, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    auto failing = scene.world->AddComponent<NavFailingBodyComponent>(owner.Value());
    REQUIRE(failing);
    // 걷는 쪽 채널을 무시해 navmesh 형상은 아니게 한다(충돌 켬·관여 가능이라 modifier만 읽는다).
    REQUIRE(scene.world->With<NavFailingBodyComponent>(
        failing.Value(), [](NavFailingBodyComponent& value) noexcept {
            return value
                       .SetCollisionResponseToChannel(CollisionChannel::Pawn,
                                                      CollisionResponse::Ignore)
                       .IsOk() &&
                   value
                       .SetCollisionResponseToChannel(CollisionChannel::Vehicle,
                                                      CollisionResponse::Ignore)
                       .IsOk();
        }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.Logged() == 1u);
    REQUIRE(scene.On(modifier, [](NavModifierComponent& value) noexcept {
        value.RefreshNavigationModifiers();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.Logged() == 1u);
}

// 42.4.2절: failsafe 상자는 주인 root 회전을 따른다(45°면 Convex 4점).
TEST(NavModifierComponent_FailsafeUsesRootRotation) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeRotation(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion()).IsOk();
    }));
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    const PhysicsSettings physics;
    NavGeometry geometry;
    auto appended = scene.On(modifier, [&](NavModifierComponent& value) noexcept {
        const NavModifierCollectContext context{*scene.world, navigation.Areas(), physics};
        return value.AppendNavigationModifiers(context, geometry);
    });
    REQUIRE(appended.IsOk());
    REQUIRE(geometry.modifiers.Size() == 1u);
    CHECK(geometry.modifiers[0].shape == NavAreaShape::Convex);
    CHECK(geometry.modifiers[0].pointCount == 4u);
    // 반 크기 100 상자를 45° 돌리면 x 범위가 중심 ± 100√2다.
    const double reach = NavModifierComponent::DefaultFailsafeExtent * 1.4142135623730951;
    CHECK(math::Abs(geometry.modifiers[0].bounds.max.x - (Left + reach)) < 1e-6);
}

// 42.4.3절: 직선 spline을 감싼 관이 구멍이고 관 밖은 그대로다. 증분 tile = 전체.
TEST(SplineNavModifier_StraightSplinePaintsTube) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier).IsNull());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAtXY(Left, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Right, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == DefaultArea);
    CHECK(scene.AreaAtXY(Clear, -SplineAside) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
    auto count = scene.CollectSpline(modifier);
    REQUIRE(count);
    CHECK(count.Value() == 1u);
}

// 42.4.3절: 닫힌 loop는 마지막 → 처음 구간을 더 칠한다. spline 닫기(UpdateSpline 통지)를 따라간다.
TEST(SplineNavModifier_ClosedLoopPaintsClosingSegment) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-600.0, -400.0, 0.0), Vec3d(600.0, -400.0, 0.0),
                            Vec3d(600.0, 400.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.world->BeginPlay());
    // 닫는 구간(600, 400) → (−600, −400)의 가운데 점(접선 (−600, 0)·(0, −400) — (−75, 50))이다.
    const double closingX = -75.0;
    const double closingY = 50.0;
    CHECK(scene.AreaAtXY(closingX, closingY) == DefaultArea);
    CHECK(scene.AreaAtXY(Clear, -400.0) == HoleArea);

    REQUIRE(scene.WithSpline(spline,
                             [](SplineComponent& value) noexcept { value.SetClosedLoop(true); }));
    CHECK(scene.Navigation()->PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(closingX, closingY) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.3절: 점이 2개 미만이면 칠하지 않는다(Warning 없음 — spline은 찾았다).
TEST(SplineNavModifier_FewerThanTwoPointsPaintsNothing) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "found no spline");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(Clear, 0.0, 0.0)};
    ObjectHandle modifier;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier).IsNull());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);
    auto count = scene.CollectSpline(modifier);
    REQUIRE(count);
    CHECK(count.Value() == 0u);
    CHECK(scene.Logged() == 0u);
}

// 42.4.3절: root가 spline이 아니거나 다른 주인의 spline을 가리키면 칠하지 않고 Warning을
// 컴포넌트마다 한 번 낸다(다시 모아도 같은 빌드 안에서는 다시 내지 않는다 — Navigation 2.7.1절
// Source 칸).
TEST(SplineNavModifier_MissingSplineWarnsOncePerComponent) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "found no spline component");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle plainModifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, plainModifier).IsNull());
    auto plainActor = scene.world->With<Component>(
        plainModifier, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(plainActor);
    auto splineModifier = scene.world->AddComponent<SplineNavModifierComponent>(plainActor.Value());
    REQUIRE(splineModifier);

    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle otherModifier;
    const ObjectHandle otherSpline = scene.AddSplineOwner(
        Vec3d(0.0, 2.0 * SplineAside, 0.0), Span<const Vec3d>(points), false, otherModifier);
    REQUIRE(!otherSpline.IsNull());
    ObjectHandle borrowerModifier;
    REQUIRE(!scene.AddOwner(Vec3d(Right, 0.0, 0.0), false, borrowerModifier).IsNull());
    auto borrowerActor = scene.world->With<Component>(
        borrowerModifier, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(borrowerActor);
    auto borrower = scene.world->AddComponent<SplineNavModifierComponent>(borrowerActor.Value());
    REQUIRE(borrower);
    REQUIRE(scene
                .OnSpline(borrower.Value(),
                          [&](SplineNavModifierComponent& value) noexcept {
                              value.SetAttachedSpline(WeakObjectRef<SplineComponent>(otherSpline));
                              return value.FindSpline().IsNull();
                          })
                .Value());

    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.Logged() == 2u);
    REQUIRE(scene.OnSpline(splineModifier.Value(), [](SplineNavModifierComponent& value) noexcept {
        value.RefreshNavigationModifiers();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.Logged() == 2u);
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);
}

// 42.4.3절: attachedSpline은 같은 주인의 root 아닌 spline이다. 일반 root를 옮기면 자식 spline 변환
// 사건으로 따라간다(TransformSource = spline).
TEST(SplineNavModifier_AttachedChildSplineFollowsRoot) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    auto owner = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(owner);
    auto plainRoot = scene.world->AddComponent<SceneComponent>(owner.Value());
    REQUIRE(plainRoot);
    const ObjectHandle root = plainRoot.Value();
    REQUIRE(scene.world
                ->With<Actor>(
                    owner.Value(),
                    [&](Actor& value) noexcept { return value.SetRootComponent(root).IsOk(); })
                .Value());
    auto spline = scene.world->AddComponent<SplineComponent>(owner.Value());
    REQUIRE(spline);
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    REQUIRE(
        scene
            .WithSpline(spline.Value(),
                        [&](SplineComponent& value) noexcept {
                            return value.AttachTo(root).IsOk() &&
                                   value.SetRelativeLocation(Vec3d(0.0, SplineAside, 0.0)).IsOk() &&
                                   value
                                       .SetSplinePoints(Span<const Vec3d>(points),
                                                        SplineCoordinateSpace::Local)
                                       .IsOk();
                        })
            .Value());
    auto modifier = scene.world->AddComponent<SplineNavModifierComponent>(owner.Value());
    REQUIRE(modifier);
    REQUIRE(scene
                .OnSpline(
                    modifier.Value(),
                    [&](SplineNavModifierComponent& value) noexcept {
                        value.SetAttachedSpline(WeakObjectRef<SplineComponent>(spline.Value()));
                        return value.SetStrokeSize(SplineStrokeWidth, SplineStrokeHeight).IsOk() &&
                               value.FindSpline() == spline.Value() &&
                               value.TransformSource() == spline.Value();
                    })
                .Value());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAtXY(Clear, SplineAside) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);

    REQUIRE(scene.MoveRoot(root, Vec3d(0.0, -SplineAside, 0.0)));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.3절: spline 점 바꿈(UpdateSpline 통지)과 spline 이동을 따라간다. 접선을 다시 계산하지 않는
// 편집(FinishEdit(false))도 알린다(Navigation 2.7.3절).
TEST(SplineNavModifier_SplineEditAndMoveFollow) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAtXY(Right, 0.0) == HoleArea);

    // 끝점을 y 1000으로 올리면 x 700의 관은 y ≈ 889로 간다.
    REQUIRE(scene
                .WithSpline(spline,
                            [](SplineComponent& value) noexcept {
                                return value
                                    .SetLocationAtSplinePoint(1, Vec3d(SplineEnd, 1000.0, 0.0),
                                                              SplineCoordinateSpace::Local)
                                    .IsOk();
                            })
                .Value());
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Right, 0.0) == DefaultArea);
    CHECK(scene.MatchesFullBuild());

    REQUIRE(scene
                .WithSpline(spline,
                            [](SplineComponent& value) noexcept {
                                return value
                                    .SetLocationAtSplinePoint(1, Vec3d(SplineEnd, 0.0, 0.0),
                                                              SplineCoordinateSpace::Local, false)
                                    .IsOk();
                            })
                .Value());
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.MatchesFullBuild());

    REQUIRE(
        scene
            .WithSpline(spline,
                        [](SplineComponent& value) noexcept {
                            value.UpdateSpline();
                            return value.SetRelativeLocation(Vec3d(0.0, -SplineAside, 0.0)).IsOk();
                        })
            .Value());
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Right, -SplineAside) == HoleArea);
    CHECK(scene.AreaAtXY(Right, 0.0) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.3절: updateNavDataOnSplineChange가 거짓이면 spline 점·이동을 따르지 않고
// UpdateNavigationWithComponentData가 반영한다.
TEST(SplineNavModifier_IgnoresSplineChangesWhenDisabled) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.OnSpline(modifier, [](SplineNavModifierComponent& value) noexcept {
        value.SetUpdateNavDataOnSplineChange(false);
    }));
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);

    REQUIRE(
        scene
            .WithSpline(spline,
                        [](SplineComponent& value) noexcept {
                            return value.SetRelativeLocation(Vec3d(0.0, SplineAside, 0.0)).IsOk() &&
                                   value
                                       .SetLocationAtSplinePoint(1, Vec3d(SplineEnd, 100.0, 0.0),
                                                                 SplineCoordinateSpace::Local)
                                       .IsOk();
                        })
            .Value());
    CHECK(navigation.PendingNavRelevantCount() == 0u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);

    REQUIRE(scene.OnSpline(modifier, [](SplineNavModifierComponent& value) noexcept {
        value.UpdateNavigationWithComponentData();
    }));
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.3절: 세밀도가 높을수록 휜 spline 조각이 많다. 직선은 조각 하나, 닫힌 직선은 둘이다.
TEST(SplineNavModifier_SegmentCountsByLod) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    const Vec3d curved[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(0.0, 600.0, 0.0),
                            Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(curved), false, modifier).IsNull());
    usize counts[4] = {};
    const NavSplineSubdivisionLod lods[4] = {
        NavSplineSubdivisionLod::Low, NavSplineSubdivisionLod::Medium,
        NavSplineSubdivisionLod::High, NavSplineSubdivisionLod::Ultra};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(scene.OnSpline(modifier, [&](SplineNavModifierComponent& value) noexcept {
            value.SetSubdivisionLod(lods[index]);
        }));
        auto count = scene.CollectSpline(modifier);
        REQUIRE(count);
        counts[index] = count.Value();
    }

    CHECK(counts[0] >= 2u);
    CHECK(counts[0] <= counts[1]);
    CHECK(counts[1] <= counts[2]);
    CHECK(counts[2] <= counts[3]);
    CHECK(counts[0] < counts[3]);

    const Vec3d straight[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle open;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(straight), false, open).IsNull());
    ObjectHandle closed;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(straight), true, closed).IsNull());
    auto openCount = scene.CollectSpline(open);
    auto closedCount = scene.CollectSpline(closed);
    REQUIRE(openCount);
    REQUIRE(closedCount);
    CHECK(openCount.Value() == 1u);
    CHECK(closedCount.Value() == 2u);
}

// 42.4.3절: 길이 0 조각(구간 경계 점 두 번)과 수직 조각(수평 hull 퇴화)은 그 조각만 건너뛴다.
TEST(SplineNavModifier_DegenerateSegmentsSkipped) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    const Vec3d points[] = {Vec3d(-300.0, 0.0, 0.0), Vec3d(300.0, 0.0, 0.0),
                            Vec3d(300.0, 0.0, 300.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    const Vec3d along(600.0, 0.0, 0.0);
    const Vec3d up(0.0, 0.0, 300.0);
    REQUIRE(scene
                .WithSpline(spline,
                            [&](SplineComponent& value) noexcept {
                                return value
                                           .SetTangentsAtSplinePoint(0, along, along,
                                                                     SplineCoordinateSpace::Local)
                                           .IsOk() &&
                                       value
                                           .SetTangentsAtSplinePoint(1, along, up,
                                                                     SplineCoordinateSpace::Local)
                                           .IsOk() &&
                                       value
                                           .SetTangentsAtSplinePoint(2, up, up,
                                                                     SplineCoordinateSpace::Local)
                                           .IsOk();
                            })
                .Value());
    auto count = scene.CollectSpline(modifier);
    REQUIRE(count);
    CHECK(count.Value() == 1u);
}

// 42.4.3절: stroke는 유한 ≥ 10이다. setter는 InvalidArgument로 값을 지키고, 직접 고친 잘못된 값은
// 수집이 거부한다.
TEST(SplineNavModifier_StrokeValidation) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    REQUIRE(
        !scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier).IsNull());
    REQUIRE(scene
                .OnSpline(modifier,
                          [](SplineNavModifierComponent& value) noexcept {
                              const double nan = platform::PlatformMath::QuietNaN<double>();
                              auto small = value.SetStrokeSize(5.0, SplineStrokeHeight);
                              auto invalid = value.SetStrokeSize(SplineStrokeWidth, nan);
                              auto minimum =
                                  value.SetStrokeSize(SplineNavModifierComponent::MinimumStrokeSize,
                                                      SplineStrokeHeight);
                              return !small && small.Error() == ErrorCode::InvalidArgument &&
                                     !invalid && invalid.Error() == ErrorCode::InvalidArgument &&
                                     minimum.IsOk() &&
                                     value.strokeWidth ==
                                         SplineNavModifierComponent::MinimumStrokeSize &&
                                     value.strokeHeight == SplineStrokeHeight;
                          })
                .Value());
    auto accepted = scene.CollectSpline(modifier);
    REQUIRE(accepted);
    CHECK(accepted.Value() == 1u);

    REQUIRE(scene.OnSpline(
        modifier, [](SplineNavModifierComponent& value) noexcept { value.strokeWidth = 5.0; }));
    auto rejected = scene.CollectSpline(modifier);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

// 42.15절 L-1: spline 월드 scale X·Y가 0이면 모든 조각이 퇴화하므로 수집이 거부한다(조용히 빠지지
// 않는다).
TEST(SplineNavModifier_ZeroHorizontalScaleRejected) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene
                .WithSpline(spline,
                            [](SplineComponent& value) noexcept {
                                return value.SetRelativeScale(Vec3d(1.0, 0.0, 1.0)).IsOk();
                            })
                .Value());
    auto rejected = scene.CollectSpline(modifier);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    REQUIRE(scene
                .WithSpline(spline,
                            [](SplineComponent& value) noexcept {
                                return value.SetRelativeScale(Vec3d(1.0, 1.0, 0.0)).IsOk();
                            })
                .Value());
    auto flat = scene.CollectSpline(modifier);
    REQUIRE(flat);
    CHECK(flat.Value() == 1u);
}

// 42.15절 L-2: 관 모양은 spline에만 달렸으므로 주인의 다른 Primitive 이동은 다시 모으지 않는다.
// spline 자신의 바뀜은 따른다.
TEST(SplineNavModifier_IgnoresOtherOwnerPrimitives) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    auto owner = scene.world->With<Component>(
        modifier, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    auto box = scene.world->AddComponent<BoxComponent>(owner.Value());
    REQUIRE(box);
    REQUIRE(scene.world
                ->With<BoxComponent>(
                    box.Value(),
                    [&](BoxComponent& value) noexcept {
                        return value.AttachTo(spline).IsOk() &&
                               value.SetBoxExtent(OwnerHalf).IsOk() &&
                               value.SetRelativeLocation(Vec3d(Left, SplineAside, 50.0)).IsOk();
                    })
                .Value());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    REQUIRE(scene
                .OnSpline(modifier,
                          [&](SplineNavModifierComponent& value) noexcept {
                              return !value.FollowsChangeOf(box.Value()) &&
                                     value.FollowsChangeOf(spline);
                          })
                .Value());

    const uint64 collected = navigation.NavRelevantCollectCount();
    REQUIRE(scene.world
                ->With<BoxComponent>(
                    box.Value(),
                    [](BoxComponent& value) noexcept {
                        return value.SetRelativeLocation(Vec3d(Right, SplineAside, 50.0)).IsOk();
                    })
                .Value());
    CHECK(navigation.PendingNavRelevantCount() == 0u);
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() == collected);
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    CHECK(scene.MatchesFullBuild());

    REQUIRE(
        scene
            .WithSpline(spline,
                        [](SplineComponent& value) noexcept {
                            return value.SetRelativeLocation(Vec3d(0.0, -SplineAside, 0.0)).IsOk();
                        })
            .Value());
    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() > collected);
    CHECK(scene.AreaAtXY(Clear, -SplineAside) == HoleArea);
}

// 42.4.1절·ERD142: Editor World에서도 등록이 modifier를 navmesh에 넣고(첫 Rebuild 훑기) 그 뒤 주인
// 이동을 따른다.
TEST(NavModifierComponent_EditorWorldRegistersAndFollows) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Editor);
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.Navigation()->Rebuild());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.AreaAt(Clear) == DefaultArea);
    REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 50.0)));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.7절 차이 8: 주인 scale이 음수여도 칠한 자리는 양수와 같다(상자 반크기 절댓값).
TEST(NavModifierComponent_NegativeScaleOwner) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(-1.0, -1.0, 1.0)).IsOk();
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(scene.AreaAt(Clear) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.11절: 게임을 끝내는 중(EndPlay의 Actor 정리)의 해제는 dirty를 쌓지 않고 Warning도 없다.
TEST(NavModifierComponent_EndPlayLeavesNoDirtyAreas) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier).IsNull());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == HoleArea);
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    REQUIRE(scene.world->EndPlay(EndPlayReason::Quit));
    CHECK(navigation.PendingNavRelevantCount() == 0u);
    CHECK(navigation.PendingTileCount() == 0u);
}

// 42.12절: 게임을 끝내는 중(EndingPlay) 다른 Actor의 정리 hook이 modifier를 새로 고치고 그 주인을
// 파괴해도 바뀜·해제 통지는 관문에서 버려진다. 끝난 뒤 상태는 OnWorldEndPlay가 dirty 영역·대기를
// 비워 관문이 없어도 같으므로 로그로 가린다: Dynamic 해제가 영역을 쌓으면 과대 dirty 영역
// Warning(문턱 1)이, Static 바뀜이 관문을 지나면 "빌드 뒤 바뀜" Info가 끝내는 동안 나온다.
TEST(NavModifierComponent_UnregisterDuringEndingPlay) {
    // 정리 hook이 modifier를 새로 고치고 주인을 파괴하게 하고 게임을 끝낸다. 먼저 만든 Actor가 먼저
    // 정리된다. 끝내는 동안 나온 로그 수를 돌려준다(시작에서 나온 로그는 빼고).
    auto endWithDestroyer = [](ModifierScene& scene, bool& destroyedTarget,
                               usize& endingLogs) noexcept {
        auto destroyer = scene.world->SpawnActor<NavDestroyerActor>();
        if (!destroyer) {
            return false;
        }

        ObjectHandle modifier;
        if (scene.AddOwner(Vec3d(Left, 0.0, 0.0), false, modifier).IsNull()) {
            return false;
        }

        auto owner = scene.world->With<Component>(
            modifier, [](Component& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            return false;
        }

        auto linked = scene.world->With<NavDestroyerActor>(
            destroyer.Value(), [&](NavDestroyerActor& value) noexcept {
                value.target = owner.Value();
                value.refresh = modifier;
                value.destroyedOut = &destroyedTarget;
            });
        if (!linked || !scene.world->BeginPlay() || scene.AreaAt(Left) != HoleArea) {
            return false;
        }

        const usize before = scene.Logged();
        if (!scene.world->EndPlay(EndPlayReason::Quit)) {
            return false;
        }

        endingLogs = scene.Logged() - before;
        return true;
    };

    {
        // Dynamic: 해제 관문이 없으면 영역을 쌓으며 과대 dirty 영역 Warning이 나온다.
        bool destroyedTarget = false;
        usize endingLogs = 0;
        ModifierScene scene(StringView(SmallDirtyWarningLayer), WorldKind::Game,
                            "Adding an oversized navigation dirty area");
        REQUIRE(scene.ready);
        REQUIRE(scene.AddFloorAndBounds());
        REQUIRE(endWithDestroyer(scene, destroyedTarget, endingLogs));
        CHECK(destroyedTarget);
        CHECK(endingLogs == 0u);
        NavigationWorldSubsystem& navigation = *scene.Navigation();
        CHECK(navigation.PendingNavRelevantCount() == 0u);
        CHECK(navigation.PendingTileCount() == 0u);
    }
    {
        // Static: 바뀜 관문이 없으면 새로 고침이 빌드 뒤 바뀜 Info를 낸다.
        bool destroyedTarget = false;
        usize endingLogs = 0;
        ModifierScene scene(StringView(), WorldKind::Game, "runtimeGeneration is Static",
                            LogLevel::Info);
        REQUIRE(scene.ready);
        REQUIRE(scene.AddFloorAndBounds());
        REQUIRE(endWithDestroyer(scene, destroyedTarget, endingLogs));
        CHECK(destroyedTarget);
        CHECK(endingLogs == 0u);
    }
}

// Navigation 2.7.1절(ND58): 주인 Primitive가 link여도(통지가 link 갈래로 나가도) 그 값 바뀜을
// modifier가 따라 다시 모은다 — 주인 따라가기는 link·사라진 link·고정 형상 갈래 앞이다. 이동이 아닌
// 값 바뀜(SetLink — DataChanged)이라 root 변환 구독은 끼지 않는다.
TEST(NavModifierComponent_FollowsLinkOwnerDataChange) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto link = scene.world->AddComponent<NavLinkComponent>(actor.Value());
    auto modifier = scene.world->AddComponent<NavModifierComponent>(actor.Value());
    REQUIRE(link);
    REQUIRE(modifier);
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(link.Value()).IsOk();
    }));
    REQUIRE(scene.world->With<NavLinkComponent>(link.Value(), [](NavLinkComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(Left, 0.0, 0.0)).IsOk();
    }));
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == HoleArea);
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    const uint64 collected = navigation.NavRelevantCollectCount();

    auto changed =
        scene.world->With<NavLinkComponent>(link.Value(), [](NavLinkComponent& value) noexcept {
            // 기본 link 하나가 있어야 한다(없으면 바꾸지 않아 아래 REQUIRE가 실패한다).
            if (value.Links().IsEmpty()) {
                return false;
            }

            NavLink moved = value.Links()[0];
            moved.right += Vec3d(0.0, LinkShift, 0.0);
            return value.SetLink(0, moved);
        });
    REQUIRE(changed);
    REQUIRE(changed.Value());
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() == collected + 1);
    // 다시 모아도 칠한 모양은 그대로다(충돌 없는 link라 failsafe 상자 — sanity 확인).
    CHECK(scene.AreaAt(Left) == HoleArea);
}

// Navigation 2.7.1절: 게임 중 등록한 modifier의 수집이 OutOfMemory면 Warning 뒤 다음 Tick에 전체를
// 다시 짓고, 그 수집(두 번째 이후 — 다시 짓기는 색인·tile마다 부를 수 있어 호출 수는 ≥ 2만 본다)이
// 성공해 칠한다 — 할당 실패가 modifier를 조용히 빠뜨리지 않는다.
TEST(NavModifierComponent_CollectOutOfMemoryRetries) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "nav relevant collection");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAt(Left) == DefaultArea);

    auto actor = scene.world->SpawnActor<NavModifierTestActor>();
    REQUIRE(actor);
    auto root = scene.world->AddComponent<SceneComponent>(actor.Value());
    REQUIRE(root);
    REQUIRE(scene.world->With<SceneComponent>(root.Value(), [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(Left, 0.0, 0.0)).IsOk();
    }));
    REQUIRE(scene.world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value()).IsOk();
    }));
    auto flaky = scene.world->AddComponent<NavFlakyModifierComponent>(actor.Value());
    REQUIRE(flaky);
    REQUIRE(scene.Settle());
    CHECK(scene.Logged() == 1u);
    CHECK(scene.AreaAt(Left) == HoleArea);
    auto calls = scene.world->With<NavFlakyModifierComponent>(
        flaky.Value(), [](NavFlakyModifierComponent& value) noexcept { return value.calls; });
    REQUIRE(calls);
    CHECK(calls.Value() >= 2u);
}

// 42.4.3절: 따르던 spline(주인 root)이 사라지면 다시 모아 관이 지워지고, 못 찾음 Warning은
// 컴포넌트마다 한 번이다.
TEST(SplineNavModifier_SplineDestroyRecollects) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Game, "found no spline");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    REQUIRE(scene.world->DestroyComponent(spline));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);
    CHECK(scene.AreaAtXY(Left, 0.0) == DefaultArea);
    CHECK(scene.Logged() == 1u);
    // 다시 모아도 Warning은 더 나지 않는다.
    REQUIRE(scene.OnSpline(modifier, [](SplineNavModifierComponent& value) noexcept {
        value.UpdateNavigationWithComponentData();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.Logged() == 1u);
    // 전체 빌드 비교는 수집 Warning 표 없이 모아 Warning을 하나 더 낸다(문맥 표 null — 매번).
    CHECK(scene.MatchesFullBuild());
}

// 42.7절 차이 8: 음수 scale spline도 관을 칠한다(관 반 폭은 절댓값 scale).
TEST(SplineNavModifier_NegativeScaleSplinePaints) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.WithSpline(spline, [](SplineComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(-1.0, -1.0, 1.0)).IsOk();
    }));
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.AreaAtXY(Left, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Right, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == DefaultArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.12절: 색인을 채우기 전(BeginPlay 전) 등록은 첫 빌드 훑기에 들고 대기는 버린다 — 다음 Tick에
// 다시 모으지 않는다.
TEST(NavModifierComponent_RegisteredBeforeIndexFill) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier).IsNull());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAt(Left) == HoleArea);
    CHECK(navigation.PendingNavRelevantCount() == 0u);
    const uint32 collected = navigation.NavRelevantCollectCount();
    REQUIRE(scene.world->Tick(TickSeconds));
    CHECK(navigation.NavRelevantCollectCount() == collected);
    CHECK(navigation.PendingTileCount() == 0u);
}

// Navigation 2.7.2절: agent 높이 포함 modifier는 agent마다 그 키로 넓힌다 — 바닥 위 140–160 cm에 뜬
// 상자는 키 200 agent 바닥만 칠하고 키 100 agent 바닥은 그대로다.
TEST(NavModifierComponent_AgentHeightsDiffer) {
    ModifierScene scene{StringView(TwoHeightsLayer)};
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    REQUIRE(!scene.AddOwner(Vec3d(Left, 0.0, FloatingZ), false, modifier).IsNull());
    REQUIRE(scene.On(modifier, [](NavModifierComponent& value) noexcept {
        value.failsafeExtent = FloatingExtent;
    }));
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    REQUIRE(navigation.AgentCount() == 2u);
    CHECK(navigation.AgentNavMesh(0).ProjectPoint(Vec3d(Left, 0.0, 0.0)).IsOk());
    CHECK(!navigation.AgentNavMesh(1).ProjectPoint(Vec3d(Left, 0.0, 0.0)).IsOk());
    CHECK(navigation.AgentNavMesh(1).ProjectPoint(Vec3d(Clear, 0.0, 0.0)).IsOk());
}

// Navigation 2.7.3절·물리 PH12b: 미루는 이동 범위 안의 주인 이동은 범위가 끝날 때 한 번 따르고,
// 되돌린 범위는 따르지 않는다.
TEST(NavModifierComponent_ScopedMovementDefersFollow) {
    ModifierScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    ObjectHandle modifier;
    const ObjectHandle root = scene.AddOwner(Vec3d(Left, 0.0, 50.0), true, modifier);
    REQUIRE(!root.IsNull());
    REQUIRE(scene.world->BeginPlay());
    NavigationWorldSubsystem& navigation = *scene.Navigation();
    CHECK(scene.AreaAt(Left) == HoleArea);
    {
        const ScopedMovementUpdate scope(*scene.world, root);
        REQUIRE(scene.MoveRoot(root, Vec3d(Clear, 0.0, 50.0)));
        REQUIRE(scene.MoveRoot(root, Vec3d(Right, 0.0, 50.0)));
        CHECK(navigation.PendingNavRelevantCount() == 0u);
    }

    CHECK(navigation.PendingNavRelevantCount() == 1u);
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAt(Left) == DefaultArea);
    CHECK(scene.AreaAt(Right) == HoleArea);
    const uint32 collected = navigation.NavRelevantCollectCount();
    {
        ScopedMovementUpdate scope(*scene.world, root);
        REQUIRE(scene.MoveRoot(root, Vec3d(Left, 0.0, 50.0)));
        scope.RevertMove();
    }

    CHECK(navigation.PendingNavRelevantCount() == 0u);
    REQUIRE(scene.Settle());
    CHECK(navigation.NavRelevantCollectCount() == collected);
    CHECK(scene.AreaAt(Right) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

// 42.4.3절: Editor World에서도 spline modifier가 첫 Rebuild에 들고 spline 점 바꿈을 따른다(ERD144).
TEST(SplineNavModifier_EditorWorldPaintsAndFollows) {
    ModifierScene scene(StringView(DynamicLayer), WorldKind::Editor);
    REQUIRE(scene.ready);
    REQUIRE(scene.AddFloorAndBounds());
    const Vec3d points[] = {Vec3d(-SplineEnd, 0.0, 0.0), Vec3d(SplineEnd, 0.0, 0.0)};
    ObjectHandle modifier;
    const ObjectHandle spline =
        scene.AddSplineOwner(Vec3d::Zero(), Span<const Vec3d>(points), false, modifier);
    REQUIRE(!spline.IsNull());
    REQUIRE(scene.Navigation()->Rebuild());
    CHECK(scene.AreaAtXY(Clear, 0.0) == HoleArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == DefaultArea);
    const Vec3d moved[] = {Vec3d(-SplineEnd, SplineAside, 0.0), Vec3d(SplineEnd, SplineAside, 0.0)};
    REQUIRE(scene.WithSpline(spline, [&](SplineComponent& value) noexcept {
        return value.SetSplinePoints(Span<const Vec3d>(moved), SplineCoordinateSpace::Local).IsOk();
    }));
    REQUIRE(scene.Settle());
    CHECK(scene.AreaAtXY(Clear, 0.0) == DefaultArea);
    CHECK(scene.AreaAtXY(Clear, SplineAside) == HoleArea);
    CHECK(scene.MatchesFullBuild());
}

} // namespace rocks::test::nav_modifier_component_tests_file
