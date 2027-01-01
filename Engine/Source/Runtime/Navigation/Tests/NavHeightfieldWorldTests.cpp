// World heightfield 컴포넌트의 navmesh 시험이다(Docs/Design/Navigation 11.6절): 수집이 샘플을
// 삼각형으로 펴지 않음, 샘플 교체 뒤 그 자리만 다시 짓기 = 전체 빌드, 이동, 아래 채우기 속성과
// NavModifierVolume 막기의 통지, 편집과 undo의 통지, DynamicModifiersOnly의 고정·거두기.
#include "../Private/NavDebugConfig.h"
#include "NavHeightfieldTestSupport.h"
#include "NavTestGeometry.h"

#include <Base/Compiler.h>
#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Navigation/NavAgentConfig.generated.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsSettings.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

#include "NavHeightfieldTestComponent.h"

namespace rocks::test::nav_heightfield_world_tests_file {

using nav_heightfield::NavFieldActor;
using nav_heightfield::NavFieldComponent;

namespace {

constexpr double TickSeconds = 1.0 / 60.0;
constexpr int MaxSettleTicks = 64;
constexpr double UpperHeight = 400.0;         // cm(뜬 판)
const Vec3d GroundHalf(3000.0, 3000.0, 10.0); // 아래 바닥 상자
const Vec3d BoundsScale(40.0, 40.0, 8.0);     // 기본 반 크기 100 → 4000 × 4000 × 800
const Vec3d CaveScale(4.0, 4.0, 1.0);         // 막는 volume 400 × 400 × 100
const Vec3d Center(0.0, 0.0, 0.0);
constexpr double Hill = 60.0; // cm(고친 높이)

constexpr const char* DynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic" } })";
constexpr const char* ModifiersOnlyLayer =
    R"({ "Navigation": { "runtimeGeneration": "DynamicModifiersOnly" } })";

struct FieldWorld {
    explicit FieldWorld(const char* layer) noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     RegisterNavigationTypes(modules).IsOk() && Register<NavFieldActor>() &&
                     Register<NavFieldComponent>() &&
                     RegisterWorldTypes(settings.registration).IsOk() &&
                     RegisterNavigationTypes(settings.registration).IsOk();
        rocks::config::ConfigContext& context = settings.Context();
        registered = registered && context.RegisterSettings<NavigationSettings>().IsOk() &&
                     navigation::RegisterNavDebugConfig(context).IsOk() &&
                     context
                         .AddLayerText(rocks::config::ConfigLayer::Engine, "Engine.json5", "Engine",
                                       "<engine>", StringView(layer, strlen(layer)))
                         .IsOk() &&
                     context.Sync().IsOk();
        subsystemTypes[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavHeightfield";
        desc.context = {0x4e415646ull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes);
        desc.settings = &context;
        desc.objects.names = &settings.names;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~FieldWorld() {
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

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world->GetSubsystem<NavigationWorldSubsystem>();
    }

    // location에 가운데를 둔 heightfield 컴포넌트다.
    ObjectHandle AddField(SharedPtr<HeightfieldData>&& samples, const Vec3d& location) noexcept {
        auto actor = world->SpawnActor<NavFieldActor>();
        if (!actor || !samples) {
            return {};
        }

        auto added = world->AddComponent<NavFieldComponent>(actor.Value());
        if (!added) {
            return {};
        }

        const Vec3d half(nav_heightfield::FieldLength * 0.5, nav_heightfield::FieldLength * 0.5,
                         0.0);
        auto placed =
            world->With<NavFieldComponent>(added.Value(), [&](NavFieldComponent& field) noexcept {
                field.SetSamples(Move(samples));
                return field.SetCollisionProfileName(nav_test_geometry::BlockProfileName).IsOk() &&
                       field.SetRelativeLocation(location - half).IsOk();
            });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    // 윗면이 z = top인 바닥 상자다.
    ObjectHandle AddSlab(double top) noexcept {
        auto actor = world->SpawnActor<NavFieldActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed = world->With<BoxComponent>(added.Value(), [top](BoxComponent& box) noexcept {
            return box.SetBoxExtent(GroundHalf).IsOk() &&
                   box.SetRelativeLocation(Vec3d(0.0, 0.0, top - GroundHalf.z)).IsOk();
        });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    bool AddGround() noexcept {
        return !AddSlab(0.0).IsNull();
    }

    bool AddBounds() noexcept {
        return world
            ->SpawnActor<NavMeshBoundsVolume>(
                SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), BoundsScale)))
            .IsOk();
    }

    // 바뀐 tile을 모두 지을 때까지 Tick한다.
    bool SettleTiles() noexcept {
        for (int tick = 0; tick < MaxSettleTicks; ++tick) {
            if (!world->Tick(TickSeconds)) {
                return false;
            }

            if (Navigation().PendingTileCount() == 0) {
                return true;
            }
        }

        return false;
    }

    // 지금 navmesh가 World를 전체로 지은 것과 같은지다.
    bool MatchesFullBuild() noexcept {
        NavigationWorldSubsystem& navigation = Navigation();
        Array<Box<double>> bounds(allocator);
        NavGeometry geometry;
        if (!CollectNavBounds(*world, bounds) ||
            !CollectNavGeometry(*world, PhysicsSettings{}, navigation.Areas(), geometry)) {
            return false;
        }

        const NavAgentConfig& agent = navigation.AgentConfig(0);
        auto full = NavMeshBuilder::Build(geometry, bounds.View(), agent.agent, agent.generation,
                                          navigation.Areas());
        Array<uint8> expected(allocator);
        Array<uint8> actual(allocator);
        return full && navigation::AppendTileBytes(full.Value(), expected) &&
               navigation::AppendTileBytes(navigation.AgentNavMesh(0), actual) &&
               !actual.IsEmpty() && expected.Size() == actual.Size() &&
               memcmp(expected.Data(), actual.Data(), expected.Size()) == 0;
    }

    bool HasNavAt(const Vec3d& point) noexcept {
        return Navigation().AgentNavMesh(0).ProjectPoint(point, Vec3d(30.0, 30.0, 100.0)).IsOk();
    }

    template <class T, class Change>
    bool Edit(ObjectHandle handle, Change&& change) noexcept {
        return world->With<T>(handle, [&](T& value) noexcept { change(value); }).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    rocks::test::config::ConfigFixture settings;
    TypeRegistrationToken tokens[2] = {};
    usize tokenCount = 0;
    WorldSubsystemType subsystemTypes[1];
    bool registered = false;
    UniquePtr<World> world;
};

#if ROCKS_WITH_EDITOR_DATA
// 객체의 필드 하나를 편집 명령처럼 쓰고 되돌린다. 마지막 Set 앞의 값을 기억한다.
class FieldEdit {
public:
    FieldEdit(FieldWorld& fixture, ObjectHandle object, const TypeId& type,
              const char* field) noexcept
        : fixture_(fixture), object_(object), before_(fixture.world->Objects().ObjectAllocator()) {
        auto lease = fixture.types.Acquire(type);
        ready_ = lease &&
                 ParsePropertyPath(lease.Value(), StringView(field, strlen(field)), path_).IsOk();
    }

    bool Set(bool value) noexcept {
        FieldValue written(fixture_.allocator);
        written.kind = ValueKind::Bool;
        written.boolean = value;
        return Write(written);
    }

    bool Set(NavigationGeometryExport value) noexcept {
        FieldValue written(fixture_.allocator);
        written.kind = ValueKind::Enum;
        written.type = TypeIdOf<NavigationGeometryExport>();
        written.signedInteger = static_cast<int64>(value);
        return Write(written);
    }

    bool Set(Name value) noexcept {
        FieldValue written(fixture_.allocator);
        written.kind = ValueKind::Name;
        written.name = value;
        return Write(written);
    }

    bool Undo() noexcept {
        World& world = *fixture_.world;
        const Guid fields[] = {path_.View().steps[0].fieldId};
        DetachedValue* const boxes[] = {&before_};
        const UndoTarget targets[] = {
            {object_, Span<const Guid>(fields, 1), Span<DetachedValue* const>(boxes, 1)}};
        return ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(targets, 1))
            .IsOk();
    }

private:
    bool Write(const FieldValue& value) noexcept {
        if (!ready_) {
            return false;
        }

        World& world = *fixture_.world;
        before_.Reset();
        if (!CaptureUndoValue(world.Objects(), world.Access(), object_,
                              path_.View().steps[0].fieldId, before_)) {
            return false;
        }

        const ObjectHandle targets[] = {object_};
        auto edited = EditField(world.Objects(), world.Access(), targets, path_.View(), value,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    FieldWorld& fixture_;
    ObjectHandle object_;
    PropertyPathBuffer path_;
    DetachedValue before_;
    bool ready_ = false;
};
#endif

// 한 모퉁이([4, 12)² 샘플)만 올린 언덕이다.
SharedPtr<HeightfieldData> RaisedCorner() noexcept {
    return nav_heightfield::MakeSamples(
        [](uint32 x, uint32 y) noexcept {
            return x >= 4 && x < 12 && y >= 4 && y < 12 ? Hill : 0.0;
        },
        [](uint32, uint32) noexcept { return false; });
}

} // namespace

TEST(NavHeightfieldWorld_CollectsSamples) {
    FieldWorld fixture(DynamicLayer);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    const ObjectHandle field = fixture.AddField(nav_heightfield::MakeHills(), Center);
    REQUIRE(!field.IsNull());
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(*fixture.world, PhysicsSettings{}, NavAreaTable(), geometry));
    REQUIRE(geometry.heightfields.Size() == 1u);
    CHECK(geometry.TriangleCount() == 0u);
    CHECK(!geometry.heightfields[0].fillUnderneath);

    REQUIRE(fixture.AddBounds());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.HasNavAt(Vec3d(1500.0, 1500.0, 60.0)));
    CHECK(!fixture.HasNavAt(Center));
    CHECK(fixture.MatchesFullBuild());
}

TEST(NavHeightfieldWorld_ChangesRebuildTiles) {
    // 샘플을 바꾸거나 옮기면 바뀐 자리를 다시 지어 전체 빌드와 같아진다.
    FieldWorld fixture(DynamicLayer);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    const ObjectHandle field = fixture.AddField(nav_heightfield::MakeFlat(), Center);
    REQUIRE(!field.IsNull());
    REQUIRE(fixture.AddBounds());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(fixture.Edit<NavFieldComponent>(
        field, [](NavFieldComponent& value) noexcept { value.SetSamples(RaisedCorner()); }));
    REQUIRE(fixture.SettleTiles());
    CHECK(navigation.BuildCount() == 1u);
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(fixture.MatchesFullBuild());

    REQUIRE(fixture.Edit<NavFieldComponent>(field, [](NavFieldComponent& value) noexcept {
        CHECK(value.SetRelativeLocation(value.RelativeLocation() + Vec3d(700.0, 0.0, 0.0)));
    }));
    REQUIRE(fixture.SettleTiles());
    CHECK(navigation.BuildCount() == 1u);
    CHECK(fixture.MatchesFullBuild());
}

TEST(NavHeightfieldWorld_FillAndMask) {
    // 바닥 위에 뜬 heightfield: 채우기를 켜면 아래 층이 없어지고, 막는 volume 자리만 남는다.
    // volume은 area가 Default라 칠하지 않는다.
    FieldWorld fixture(DynamicLayer);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.AddGround());
    const ObjectHandle field =
        fixture.AddField(nav_heightfield::MakeFlat(), Vec3d(0.0, 0.0, UpperHeight));
    REQUIRE(!field.IsNull());
    REQUIRE(fixture.AddBounds());
    REQUIRE(fixture.world->BeginPlay());
    const Vec3d away(2000.0, 2000.0, 0.0);
    const Vec3d upper(0.0, 0.0, UpperHeight);
    CHECK(fixture.HasNavAt(Center) && fixture.HasNavAt(away) && fixture.HasNavAt(upper));

    REQUIRE(fixture.Edit<PrimitiveComponent>(field, [](PrimitiveComponent& value) noexcept {
        value.SetFillCollisionUnderneathForNavigation(true);
        CHECK(value.FillsCollisionUnderneathForNavigation());
    }));
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center) && !fixture.HasNavAt(away) && fixture.HasNavAt(upper));
    CHECK(fixture.MatchesFullBuild());

    auto cave = fixture.world->SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Center, CaveScale)));
    REQUIRE(cave);
    auto area = fixture.settings.names.TryIntern(NavAreaDefaultName);
    REQUIRE(area);
    REQUIRE(fixture.Edit<NavModifierVolume>(cave.Value(), [&](NavModifierVolume& volume) noexcept {
        volume.SetArea(area.Value());
        volume.SetMaskFillCollisionUnderneath(true);
        CHECK(volume.MasksFillCollisionUnderneath());
    }));
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center) && !fixture.HasNavAt(away) && fixture.HasNavAt(upper));
    CHECK(fixture.MatchesFullBuild());

    // 막기를 끄면 다시 찬다.
    REQUIRE(fixture.Edit<NavModifierVolume>(cave.Value(), [](NavModifierVolume& volume) noexcept {
        volume.SetMaskFillCollisionUnderneath(false);
    }));
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center));
    CHECK(fixture.MatchesFullBuild());
    CHECK(fixture.Navigation().BuildCount() == 1u);
}

#if ROCKS_WITH_EDITOR_DATA
TEST(NavHeightfieldWorld_EditAndUndoNotify) {
    // 편집 명령과 undo로 바꾼 값도 navmesh에 든다(필드를 바로 쓰는 길이라 실행 중 setter를 지나지
    // 않는다): 컴포넌트의 채우기·관여·형상 내보내기, volume의 막기와 area.
    FieldWorld fixture(DynamicLayer);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.AddGround());
    const ObjectHandle roof = fixture.AddSlab(UpperHeight);
    REQUIRE(!roof.IsNull());
    auto cave = fixture.world->SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Center, CaveScale)));
    REQUIRE(cave);
    auto area = fixture.settings.names.TryIntern(NavAreaDefaultName);
    REQUIRE(area);
    REQUIRE(fixture.Edit<NavModifierVolume>(
        cave.Value(), [&](NavModifierVolume& volume) noexcept { volume.SetArea(area.Value()); }));
    REQUIRE(fixture.AddBounds());
    REQUIRE(fixture.world->BeginPlay());
    const Vec3d away(2000.0, 2000.0, 0.0);
    const Vec3d upper(0.0, 0.0, UpperHeight);
    CHECK(fixture.HasNavAt(Center) && fixture.HasNavAt(away) && fixture.HasNavAt(upper));

    // 채우기: 켜면 아래가 없어지고 undo하면 돌아온다.
    FieldEdit fill(fixture, roof, ObjectTypeIdOf<BoxComponent>(),
                   "fillCollisionUnderneathForNavigation");
    REQUIRE(fill.Set(true));
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center) && !fixture.HasNavAt(away) && fixture.HasNavAt(upper));
    CHECK(fixture.MatchesFullBuild());
    REQUIRE(fill.Undo());
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center) && fixture.HasNavAt(away));

    // 막기: 채운 뒤 volume 자리만 남는다.
    REQUIRE(fill.Set(true));
    FieldEdit mask(fixture, cave.Value(), ObjectTypeIdOf<NavModifierVolume>(),
                   "maskFillCollisionUnderneath");
    REQUIRE(mask.Set(true));
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center) && !fixture.HasNavAt(away));
    CHECK(fixture.MatchesFullBuild());
    REQUIRE(mask.Undo());
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center));

    // 관여: 끄면 위 층이 빠지고 그 아래 채우기도 없어진다.
    FieldEdit relevant(fixture, roof, ObjectTypeIdOf<BoxComponent>(), "canEverAffectNavigation");
    REQUIRE(relevant.Set(false));
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center) && !fixture.HasNavAt(upper));
    REQUIRE(relevant.Undo());
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center) && fixture.HasNavAt(upper));

    // 형상 내보내기: Never도 위 층과 그 아래 채우기를 뺀다.
    FieldEdit exported(fixture, roof, ObjectTypeIdOf<BoxComponent>(), "navigationGeometryExport");
    REQUIRE(exported.Set(NavigationGeometryExport::Never));
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center) && !fixture.HasNavAt(upper));
    CHECK(fixture.MatchesFullBuild());
    REQUIRE(exported.Undo());
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center) && fixture.HasNavAt(upper));

    // area: 비우면(Null) volume 자리에 구멍이 난다.
    REQUIRE(fill.Set(false));
    REQUIRE(fixture.SettleTiles());
    REQUIRE(fixture.HasNavAt(Center));
    FieldEdit painted(fixture, cave.Value(), ObjectTypeIdOf<NavModifierVolume>(), "area");
    REQUIRE(painted.Set(Name{}));
    REQUIRE(fixture.SettleTiles());
    CHECK(!fixture.HasNavAt(Center) && fixture.HasNavAt(away));
    REQUIRE(painted.Undo());
    REQUIRE(fixture.SettleTiles());
    CHECK(fixture.HasNavAt(Center));
    CHECK(fixture.MatchesFullBuild());
    CHECK(fixture.Navigation().BuildCount() == 1u);
}
#endif

TEST(NavHeightfieldWorld_ModifiersOnlyFreezes) {
    // DynamicModifiersOnly는 heightfield를 고정한다. 샘플을 바꿔도 그대로이고, 막는 volume을 놓아
    // tile을 다시 지으면 고정한 샘플(채우기 포함)으로 짓는다.
    FieldWorld fixture(ModifiersOnlyLayer);
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.AddGround());
    const ObjectHandle field =
        fixture.AddField(nav_heightfield::MakeFlat(), Vec3d(0.0, 0.0, UpperHeight));
    REQUIRE(!field.IsNull());
    REQUIRE(fixture.Edit<PrimitiveComponent>(field, [](PrimitiveComponent& value) noexcept {
        value.SetFillCollisionUnderneathForNavigation(true);
    }));
    REQUIRE(fixture.AddBounds());
    REQUIRE(fixture.world->BeginPlay());
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    CHECK(navigation.FrozenHeightfieldCount() == 1u);
    CHECK(navigation.FrozenStoredHeightfieldCount() == 1u);
    CHECK(navigation.FrozenIndexCount() > 0u);
    CHECK(!fixture.HasNavAt(Center));

    REQUIRE(fixture.Edit<NavFieldComponent>(
        field, [](NavFieldComponent& value) noexcept { value.SetSamples({}); }));
    REQUIRE(fixture.SettleTiles());
    CHECK(navigation.TileRebuildCount() == 0u);

    auto cave = fixture.world->SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Center, CaveScale)));
    REQUIRE(cave);
    auto area = fixture.settings.names.TryIntern(NavAreaDefaultName);
    REQUIRE(area);
    REQUIRE(fixture.Edit<NavModifierVolume>(cave.Value(), [&](NavModifierVolume& volume) noexcept {
        volume.SetArea(area.Value());
        volume.SetMaskFillCollisionUnderneath(true);
    }));
    REQUIRE(fixture.SettleTiles());
    CHECK(navigation.TileRebuildCount() > 0u);
    CHECK(fixture.HasNavAt(Center));
    CHECK(fixture.HasNavAt(Vec3d(0.0, 0.0, UpperHeight)));
    CHECK(!fixture.HasNavAt(Vec3d(2000.0, 2000.0, 0.0)));
    CHECK(navigation.FrozenHeightfieldCount() == 1u);
}

} // namespace rocks::test::nav_heightfield_world_tests_file
