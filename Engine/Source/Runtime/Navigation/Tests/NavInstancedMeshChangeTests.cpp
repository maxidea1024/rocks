// 실행 중 인스턴스 바뀜을 navmesh가 따라가는지 보는 시험이다(Docs/Design/Navigation 13.7절 NV13b):
// 전체 빌드와 같은 결과, 바뀐 tile만 다시 짓기, 한 프레임 묶기, 대기 중에 끼어드는 일, 고정, 할당
// 실패.
#include "NavInstancedMeshTestSupport.h"
#include "NavMapSettingsTestSupport.h"
#include "NavStreamedLevelFixture.h"

#include <Config/CVarAccess.h>
#include <World/Physics/BodyGeometry.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/BoxComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

namespace rocks::test::nav_instanced_mesh_change_tests_file {

using namespace nav_instanced_mesh;
using namespace nav_map_settings_test_support;
using namespace nav_streamed_level_fixture;

namespace {

// tile 경계(1,000 cm 배수)에서 떨어진 자리다.
const Vec3d First(-1400.0, -1400.0, 0.0);
const Vec3d Second(1400.0, -1400.0, 0.0);
const Vec3d Third(1400.0, 1500.0, 0.0);
// 처음 인스턴스가 놓이는 자리다.
const Vec3d Spots[] = {First, Second, Third};
const Vec3d Free(-1400.0, 1500.0, 0.0);

// 바닥과 인스턴스 셋이 있는 World다.
struct Scene {
    explicit Scene(StringView layer = StringView(DynamicLayer)) noexcept
        : fixture(layer), mesh(fixture) {
        const Transform instances[] = {Place(First), Place(Second), Place(Third)};
        if (fixture.ready && mesh.ready && fixture.AddWideFloor()) {
            component = AddInstanced(fixture, &mesh, Transform::Identity(), instances);
        }

        ready = !component.IsNull() && fixture.world->BeginPlay().IsOk();
    }

    template <class Fn>
    bool Edit(Fn&& edit) noexcept {
        return EditInstances(fixture, component, edit);
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return fixture.Navigation();
    }

    ObjectHandle Owner() noexcept {
        ObjectHandle owner;
        (void)Edit([&](InstancedStaticMeshComponent& value) noexcept { owner = value.GetOwner(); });
        return owner;
    }

    AttachFixture fixture;
    CubeMesh mesh;
    ObjectHandle component;
    bool ready = false;
};

// 지금 인스턴스를 처음부터 놓고 지은 World와 agent 0 navmesh의 byte가 같은지다.
bool SameAsFresh(AttachFixture& fixture, ObjectHandle component) noexcept {
    Array<Transform> instances(fixture.allocator);
    bool read = true;
    if (!component.IsNull()) {
        read = EditInstances(fixture, component,
                             [&](InstancedStaticMeshComponent& value) noexcept {
                                 for (int32 index = 0; index < value.GetInstanceCount(); ++index) {
                                     auto at = value.GetInstanceTransform(index, true);
                                     read = read && at && instances.TryPushBack(at.Value());
                                 }
                             }) &&
               read;
    }

    // fresh의 설정 문맥이 이 스레드의 CVar 묶음을 가져가면, fresh가 없어진 뒤 fixture를 Tick할 수
    // 없다.
    const cvar::ContextLaneBinding lane{fixture.settings.Context()};
    AttachFixture fresh;
    const CubeMesh mesh(fresh);
    if (!read || !fresh.ready || !mesh.ready || !fresh.AddWideFloor() ||
        AddInstanced(fresh, &mesh, Transform::Identity(), instances.View()).IsNull() ||
        !fresh.world->BeginPlay()) {
        return false;
    }

    return SameBytes(TileBytes(fixture.Navigation().AgentNavMesh(0)),
                     TileBytes(fresh.Navigation().AgentNavMesh(0)));
}

// values를 SetInstances로 넣는다.
bool SetAll(Scene& scene, Span<const Transform> values, float custom) noexcept {
    Allocator& allocator = scene.fixture.allocator;
    Array<InstancedStaticMeshInstanceData> data(allocator);
    Array<float> floats(allocator);
    for (const Transform& value : values) {
        InstancedStaticMeshInstanceData entry;
        entry.transform = value;
        if (!data.TryPushBack(entry) || !floats.TryPushBack(custom)) {
            return false;
        }
    }

    InstancedStaticMeshInstances instances(allocator);
    if (!instances.Assign(Move(data), Move(floats), 1)) {
        return false;
    }

    bool set = false;
    return scene.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        set = value.SetInstances(Move(instances)).IsOk();
    }) && set;
}

// 인스턴스 표면을 내는 상자다. failing이면 인스턴스 모으기가 할당에 실패한다.
class NavScatteredBoxComponent final : public BoxComponent {
    ROCKS_NATIVE_TYPE(NavScatteredBoxComponent, BoxComponent, 0x6e61767363617474ull,
                      0x71b0e5c49d2a863full)

public:
    explicit NavScatteredBoxComponent(Allocator& allocator) noexcept : BoxComponent(allocator) {
        SetCanEverAffectNavigation(true);
    }

    bool IsNavigationRelevant() const noexcept override {
        return true;
    }

    bool HasNavigationInstances() const noexcept override {
        return true;
    }

    Result<void> BuildBodyGeometry(BodyGeometry& out) const noexcept override {
        return out.Add(BodyShapeElement::Box(Vec3d(CubeHalf, CubeHalf, CubeHalf)));
    }

    Result<void> AppendNavigationInstances(Array<Transform>& out) const noexcept override {
        return failing ? Result<void>::Failure(ErrorCode::OutOfMemory)
                       : out.TryPushBack(Place(spot));
    }

    Vec3d spot = Free;
    bool failing = false;
};

ObjectHandle AddScattered(AttachFixture& fixture, bool failing, ObjectHandle level = {}) noexcept {
    SpawnParams params;
    params.level = level;
    auto actor = fixture.world->SpawnActor<Actor>(params);
    if (!actor) {
        return {};
    }

    auto added = fixture.world->AddComponent<NavScatteredBoxComponent>(actor.Value());
    if (!added) {
        return {};
    }

    (void)fixture.world->With<NavScatteredBoxComponent>(
        added.Value(), [&](NavScatteredBoxComponent& value) noexcept {
            value.failing = failing;
            value.NotifyNavigationDataChanged();
        });
    return added.Value();
}

bool RegisterScattered(AttachFixture& fixture) noexcept {
    auto token = RegisterNativeClass<NavScatteredBoxComponent>(fixture.types);
    if (!token) {
        return false;
    }

    fixture.fieldTokens[fixture.fieldTokenCount++] = token.Value();
    return true;
}

} // namespace

TEST(NavInstancedChange_MatchesAFullBuild) {
    // 바뀜마다 바뀐 tile만 지은 navmesh가 처음부터 지은 것과 byte까지 같다.
    using Change = bool (*)(InstancedStaticMeshComponent&) noexcept;
    const Change changes[] = {
        [](InstancedStaticMeshComponent& value) noexcept {
            return value.AddInstance(Place(Free, 30.0)).IsOk();
        },
        // 앞으로 당기는 지우기다.
        [](InstancedStaticMeshComponent& value) noexcept { return value.RemoveInstance(0).IsOk(); },
        // 겹쳐 놓아 넣는 차례가 결과를 바꿀 수 있게 한다.
        [](InstancedStaticMeshComponent& value) noexcept {
            const Transform stacked[] = {Place(First, 15.0), Place(First, 40.0),
                                         Place(First + Vec3d(60.0, 0.0, 40.0), 70.0)};
            return value.AddInstances(stacked).IsOk();
        },
        // 바꿔 지우기는 마지막 인스턴스의 차례를 바꾼다.
        [](InstancedStaticMeshComponent& value) noexcept {
            value.SetSupportRemoveAtSwap(true);
            return value.RemoveInstance(3).IsOk();
        },
        [](InstancedStaticMeshComponent& value) noexcept {
            const int32 indices[] = {0, 2};
            return value.RemoveInstances(indices).IsOk();
        },
        [](InstancedStaticMeshComponent& value) noexcept {
            return value.UpdateInstanceTransform(0, Place(Second, 20.0), true, TeleportMode::None)
                .IsOk();
        },
        [](InstancedStaticMeshComponent& value) noexcept {
            const Transform moved[] = {Place(Third), Place(Free)};
            return value.BatchUpdateInstancesTransforms(0, moved, false, TeleportMode::None).IsOk();
        },
        [](InstancedStaticMeshComponent& value) noexcept { return value.ClearInstances().IsOk(); },
        // 0개와 1개를 오가면 관여가 바뀐다.
        [](InstancedStaticMeshComponent& value) noexcept {
            return value.AddInstance(Place(First)).IsOk();
        },
        [](InstancedStaticMeshComponent& value) noexcept { return value.RemoveInstance(0).IsOk(); },
    };
    Scene scene;
    REQUIRE(scene.ready);
    CHECK(SameAsFresh(scene.fixture, scene.component));
    for (const Change change : changes) {
        bool changed = false;
        REQUIRE(scene.Edit(
            [&](InstancedStaticMeshComponent& value) noexcept { changed = change(value); }));
        REQUIRE(changed);
        CHECK(scene.Navigation().PendingInstancedCount() == 1u);
        REQUIRE(SettleTiles(scene.fixture));
        CHECK(scene.Navigation().PendingInstancedCount() == 0u);
        CHECK(SameAsFresh(scene.fixture, scene.component));
    }

    CHECK(scene.Navigation().BuildCount() == 1u);
}

TEST(NavInstancedChange_RebuildsOnlyTouchedTiles) {
    // 인스턴스 하나를 옮기면 일반 메시 하나를 옮길 때와 같은 수의 tile만 짓는다.
    Scene scene;
    REQUIRE(scene.ready);
    AttachFixture ordinary{StringView(DynamicLayer)};
    REQUIRE(ordinary.ready);
    const CubeMesh mesh(ordinary);
    REQUIRE(mesh.ready && ordinary.AddWideFloor());
    ObjectHandle second;
    for (const Vec3d& spot : Spots) {
        const ObjectHandle added = AddMesh(ordinary, mesh, Place(spot));
        REQUIRE(!added.IsNull());
        second = spot == Second ? added : second;
    }

    REQUIRE(
        ordinary.world->With<StaticMeshComponent>(second, [](StaticMeshComponent& value) noexcept {
            value.SetMobility(ComponentMobility::Movable);
        }));
    REQUIRE(ordinary.world->BeginPlay());

    const Vec3d moved = Second + Vec3d(100.0, 100.0, 0.0);
    REQUIRE(scene.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.UpdateInstanceTransform(1, Place(moved), true, TeleportMode::None));
    }));
    REQUIRE(
        ordinary.world->With<StaticMeshComponent>(second, [&](StaticMeshComponent& value) noexcept {
            CHECK(value.SetRelativeLocation(moved));
        }));
    REQUIRE(SettleTiles(scene.fixture) && SettleTiles(ordinary));
    const uint64 rebuilt = scene.Navigation().TileRebuildCount();
    CHECK(rebuilt != 0u);
    CHECK(rebuilt == ordinary.Navigation().TileRebuildCount());
    CHECK(rebuilt < scene.Navigation().AgentNavMesh(0).TileCount());
}

TEST(NavInstancedChange_ScatteredMeshSkipsTheMiddle) {
    // 멀리 떨어진 인스턴스를 실행 중에 등록하면 그 사이의 tile은 짓지 않는다.
    AttachFixture instanced{StringView(DynamicLayer)};
    AttachFixture ordinary{StringView(DynamicLayer)};
    REQUIRE(instanced.ready && ordinary.ready);
    const CubeMesh mesh(instanced);
    const CubeMesh ordinaryMesh(ordinary);
    REQUIRE(mesh.ready && ordinaryMesh.ready);
    REQUIRE(instanced.AddWideFloor() && ordinary.AddWideFloor());
    REQUIRE(instanced.world->BeginPlay() && ordinary.world->BeginPlay());
    const Transform ends[] = {Place(First), Place(Third)};
    REQUIRE(!AddInstanced(instanced, &mesh, Transform::Identity(), ends).IsNull());
    for (const Transform& end : ends) {
        REQUIRE(!AddMesh(ordinary, ordinaryMesh, end).IsNull());
    }

    REQUIRE(SettleTiles(instanced) && SettleTiles(ordinary));
    CHECK(!HasNav(instanced, First) && !HasNav(instanced, Third));
    CHECK(instanced.Navigation().TileRebuildCount() != 0u);
    CHECK(instanced.Navigation().TileRebuildCount() == ordinary.Navigation().TileRebuildCount());
}

TEST(NavInstancedChange_OneFrameCollectsOnce) {
    // 한 프레임에 몇 번을 바꾸든 표면은 한 번 만든다. 바뀐 자리가 1,024곳을 넘어도 결과가 같다.
    Scene scene;
    REQUIRE(scene.ready);
    constexpr int32 Side = 40;
    const uint64 before = scene.Navigation().InstancedCollectCount();
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        for (int32 at = 0; at < Side * Side; ++at) {
            CHECK(value.AddInstance(
                Place(Vec3d(-400.0 + 20.0 * (at % Side), -400.0 + 20.0 * (at / Side), 0.0))));
        }
    }));
    CHECK(scene.Navigation().PendingInstancedCount() == 1u);
    CHECK(scene.Navigation().InstancedCollectCount() == before);
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(scene.Navigation().InstancedCollectCount() == before + 1u);
    CHECK(!HasNav(scene.fixture, Vec3d::Zero()));
    CHECK(SameAsFresh(scene.fixture, scene.component));

    // 한 번의 호출로 모두 옮긴다.
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.BatchUpdateInstancesTransform(3, Side * Side, Place(Free), true,
                                                  TeleportMode::None));
    }));
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(HasNav(scene.fixture, Vec3d::Zero()));
    CHECK(SameAsFresh(scene.fixture, scene.component));
}

TEST(NavInstancedChange_UnchangedInstancesKeepTiles) {
    // 통째로 바꾸는 편집은 앞뒤를 견준다. 사용자 값만 다르면 짓지 않고, 하나만 다르면 그 자리만
    // 짓는다.
    Scene scene;
    REQUIRE(scene.ready);
    Transform values[] = {Place(First), Place(Second), Place(Third)};
    REQUIRE(SetAll(scene, values, 1.0f));
    REQUIRE(SettleTiles(scene.fixture));
    REQUIRE(SetAll(scene, values, 2.0f));
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(scene.Navigation().TileRebuildCount() == 0u);

    values[1] = Place(Second + Vec3d(100.0, 100.0, 0.0));
    REQUIRE(SetAll(scene, values, 2.0f));
    REQUIRE(SettleTiles(scene.fixture));
    const uint64 replaced = scene.Navigation().TileRebuildCount();
    Scene moved;
    REQUIRE(moved.ready);
    REQUIRE(moved.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.UpdateInstanceTransform(1, values[1], true, TeleportMode::None));
    }));
    REQUIRE(SettleTiles(moved.fixture));
    CHECK(replaced != 0u && replaced == moved.Navigation().TileRebuildCount());
    CHECK(SameAsFresh(scene.fixture, scene.component));
}

TEST(NavInstancedChange_SameFrameSequences) {
    // 더한 뒤 지움.
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(Free)));
        CHECK(value.RemoveInstance(3));
    }));
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(SameAsFresh(scene.fixture, scene.component));

    // 지운 뒤 비우고 다시 더함.
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.RemoveInstance(0));
        CHECK(value.ClearInstances());
        CHECK(value.AddInstance(Place(Second)));
    }));
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(SameAsFresh(scene.fixture, scene.component));

    // 바꾼 뒤 컴포넌트를 옮김.
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(First)));
        CHECK(value.SetRelativeTransform(Place(Vec3d(200.0, 100.0, 0.0), 10.0)));
    }));
    REQUIRE(SettleTiles(scene.fixture));
    CHECK(SameAsFresh(scene.fixture, scene.component));

    // 바꾼 뒤 직접 다시 지음. 대기는 그 빌드가 비운다.
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(Free), true));
    }));
    REQUIRE(scene.Navigation().Rebuild());
    CHECK(scene.Navigation().PendingInstancedCount() == 0u);
    CHECK(SameAsFresh(scene.fixture, scene.component));

    // 바꾼 뒤 파괴함.
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(Third), true));
    }));
    REQUIRE(scene.fixture.world->DestroyActor(scene.Owner()));
    REQUIRE(scene.fixture.TickAfterDestroy() && SettleTiles(scene.fixture));
    CHECK(scene.Navigation().PendingInstancedCount() == 0u);
    CHECK(SameAsFresh(scene.fixture, {}));
}

TEST(NavInstancedChange_MeshLoadsLater) {
    // 메시를 읽기 전에는 놓을 형상이 없어 tile을 짓지 않는다. 읽으면 그동안 더한 것까지 한 번에
    // 들어간다.
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready && fixture.AddWideFloor());
    const Transform instances[] = {Place(First)};
    const ObjectHandle component = AddInstanced(fixture, nullptr, Transform::Identity(), instances);
    REQUIRE(!component.IsNull());
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(EditInstances(fixture, component, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(Third)));
    }));
    REQUIRE(SettleTiles(fixture));
    CHECK(fixture.Navigation().TileRebuildCount() == 0u);
    CHECK(HasNav(fixture, First) && HasNav(fixture, Third));

    const uint64 before = fixture.Navigation().InstancedCollectCount();
    REQUIRE(EditInstances(fixture, component, [&](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.ApplyLoadedMeshInfo(CubeAsset, mesh.info));
    }));
    REQUIRE(SettleTiles(fixture));
    CHECK(fixture.Navigation().InstancedCollectCount() == before + 1u);
    CHECK(!HasNav(fixture, First) && !HasNav(fixture, Third));
    CHECK(SameAsFresh(fixture, component));
}

TEST(NavInstancedChange_StoppingKeepsPendingChange) {
    // 갱신을 멈추는 덮어쓰기와 같은 프레임에 옮긴 인스턴스도 navmesh에 담는다.
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Edit([](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.UpdateInstanceTransform(0, Place(Free), true, TeleportMode::None));
    }));
    MapChoice fixed;
    fixed.strictlyStatic = true;
    REQUIRE(
        !SpawnOverride(*scene.fixture.world, fixed, NavigationOverridePolicy::Override).IsNull());
    REQUIRE(TickTimes(scene.fixture, 2));
    CHECK(scene.Navigation().RuntimeGeneration() == NavRuntimeGeneration::Static);
    CHECK(scene.Navigation().PendingInstancedCount() == 0u);
    CHECK(HasNav(scene.fixture, First));
    CHECK(!HasNav(scene.fixture, Free));
}

TEST(NavInstancedChange_ExportSeesPendingChange) {
    // Tick 전에 Actor를 빼고 저장해도, 빼면서 다시 짓는 tile에는 막 더한 인스턴스가 든다. 옛
    // 인스턴스가 닿지 않는 tile을 쓴다. 닿으면 색인이 낡았어도 컴포넌트를 다시 모은다.
    Scene scene;
    REQUIRE(scene.ready);
    const Vec3d added(-2600.0, 1500.0, 0.0);
    const Vec3d beside = added + Vec3d(250.0, 0.0, 0.0);
    const NavMesh& navMesh = scene.Navigation().AgentNavMesh(0);
    const NavTileCoord tile = TileAt(navMesh, added, DefaultTileWidth);
    REQUIRE(TileAt(navMesh, beside, DefaultTileWidth) == tile);
    REQUIRE(TileAt(navMesh, Vec3d(First.x - 2.0 * CubeHalf, added.y, 0.0), DefaultTileWidth) !=
            tile);
    const ObjectHandle wall = AddMesh(scene.fixture, scene.mesh, Place(beside));
    REQUIRE(!wall.IsNull());
    REQUIRE(SettleTiles(scene.fixture));
    REQUIRE(!HasNav(scene.fixture, beside));
    REQUIRE(scene.Edit([&](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.AddInstance(Place(added)));
    }));
    ObjectHandle owner;
    REQUIRE(scene.fixture.world->With<StaticMeshComponent>(
        wall, [&](StaticMeshComponent& value) noexcept { owner = value.GetOwner(); }));
    const ObjectHandle excluded[] = {owner};
    Array<uint8> bytes(NavigationAllocator());
    REQUIRE(scene.Navigation().ExportLevelData(scene.fixture.world->PersistentLevel(), excluded,
                                               bytes));
    CHECK(scene.Navigation().PendingInstancedCount() == 0u);

    AttachFixture loaded;
    REQUIRE(loaded.ready);
    REQUIRE(!loaded.AdoptLevel(bytes.View()).IsNull());
    REQUIRE(loaded.world->BeginPlay());
    CHECK(HasNav(loaded, beside));
    CHECK(!HasNav(loaded, added));
}

TEST(NavInstancedChange_AdoptionFreezesStoredShape) {
    // DynamicModifiersOnly는 편입이 끝날 때의 인스턴스를 고정한다. 그 뒤 게임이 옮기거나 지워도,
    // 다시 지은 tile은 저장한 형상을 쓴다.
    const Transform instances[] = {Place(First), Place(Third)};
    const Array<uint8> bare = WideFloorData({}, {});
    const Array<uint8> data = LevelData(WideBox, [&](AttachFixture& f) noexcept {
        const CubeMesh mesh(f);
        return mesh.ready && f.AddWideFloor() &&
               !AddInstanced(f, &mesh, Transform::Identity(), instances).IsNull();
    });
    REQUIRE(!bare.IsEmpty() && !data.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready);
    const CubeMesh mesh(fixture);
    REQUIRE(mesh.ready);
    const ObjectHandle home = fixture.AdoptLevel(bare.View());
    REQUIRE(!home.IsNull());
    REQUIRE(fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                           Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ), home));
    fixture.FinishAdoption(home);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!fixture.AddHole(Free).IsNull());
    REQUIRE(SettleTiles(fixture));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.GeometryFreezeCount() == 1u);

    const ObjectHandle level = fixture.AdoptLevel(data.View());
    REQUIRE(!level.IsNull());
    const ObjectHandle component =
        AddInstanced(fixture, &mesh, Transform::Identity(), instances, level);
    REQUIRE(!component.IsNull());
    CHECK(navigation.PendingInstancedCount() == 1u);
    fixture.FinishAdoption(level);
    CHECK(navigation.PendingInstancedCount() == 0u);
    CHECK(navigation.FrozenInstancedCount() == 1u);

    REQUIRE(EditInstances(fixture, component, [](InstancedStaticMeshComponent& value) noexcept {
        CHECK(value.UpdateInstanceTransform(0, Place(Second), true, TeleportMode::None));
        CHECK(value.RemoveInstance(1));
    }));
    for (const Vec3d& spot : Spots) {
        REQUIRE(!fixture.AddHole(spot + Vec3d(0.0, 350.0, 0.0)).IsNull());
    }

    REQUIRE(SettleTiles(fixture));
    CHECK(navigation.GeometryFreezeCount() == 1u);
    CHECK(!HasNav(fixture, First) && !HasNav(fixture, Third));
    CHECK(HasNav(fixture, Second));
    REQUIRE(fixture.world->DestroyLevel(level));
    REQUIRE(fixture.TickAfterDestroy() && SettleTiles(fixture));
    CHECK(navigation.FrozenInstancedCount() == 0u);
}

TEST(NavInstancedChange_FailedCollectionIsRetried) {
    // 형상으로 지은 World는 전체를 다시 지으며 되풀이하고, 메모리가 돌아오면 담는다.
    AttachFixture fixture{StringView(DynamicLayer)};
    REQUIRE(fixture.ready && RegisterScattered(fixture) && fixture.AddWideFloor());
    REQUIRE(fixture.world->BeginPlay());
    const ObjectHandle component = AddScattered(fixture, true);
    REQUIRE(!component.IsNull());
    REQUIRE(fixture.Tick() && fixture.Tick());
    CHECK(HasNav(fixture, Free));
    REQUIRE(fixture.world->With<NavScatteredBoxComponent>(
        component, [](NavScatteredBoxComponent& value) noexcept { value.failing = false; }));
    REQUIRE(fixture.Tick() && SettleTiles(fixture));
    CHECK(!HasNav(fixture, Free));
    CHECK(fixture.Navigation().PendingInstancedCount() == 0u);
}

TEST(NavInstancedChange_FailedFreezeStaysPending) {
    // 고정할 형상을 모으지 못하면 대기에 남고, 다음 Tick에 고정한다.
    const Array<uint8> bare = WideFloorData({}, {});
    REQUIRE(!bare.IsEmpty());
    AttachFixture fixture{StringView(ModifiersOnlyLayer)};
    REQUIRE(fixture.ready && RegisterScattered(fixture));
    const ObjectHandle home = fixture.AdoptLevel(bare.View());
    REQUIRE(!home.IsNull());
    REQUIRE(fixture.AddBox(Vec3d(0.0, 0.0, -SlabHalfZ),
                           Vec3d(WideFloorHalf, WideFloorHalf, SlabHalfZ), home));
    fixture.FinishAdoption(home);
    REQUIRE(fixture.world->BeginPlay());
    REQUIRE(!fixture.AddHole(Second).IsNull());
    REQUIRE(SettleTiles(fixture));
    NavigationWorldSubsystem& navigation = fixture.Navigation();
    REQUIRE(navigation.GeometryFreezeCount() == 1u);

    const ObjectHandle level = fixture.AdoptLevel(bare.View());
    REQUIRE(!level.IsNull());
    const ObjectHandle component = AddScattered(fixture, true, level);
    REQUIRE(!component.IsNull());
    fixture.FinishAdoption(level);
    CHECK(navigation.PendingInstancedCount() == 1u);
    REQUIRE(!fixture.AddHole(Free + Vec3d(0.0, 350.0, 0.0)).IsNull());
    const uint64 rebuilt = navigation.TileRebuildCount();
    REQUIRE(fixture.Tick() && fixture.Tick());
    // 고정하지 못한 채로 tile을 짓지 않는다.
    CHECK(navigation.PendingInstancedCount() == 1u);
    CHECK(navigation.TileRebuildCount() == rebuilt);

    REQUIRE(fixture.world->With<NavScatteredBoxComponent>(
        component, [](NavScatteredBoxComponent& value) noexcept { value.failing = false; }));
    REQUIRE(fixture.Tick() && SettleTiles(fixture));
    CHECK(navigation.PendingInstancedCount() == 0u);
    CHECK(navigation.FrozenInstancedCount() == 1u);
    CHECK(navigation.TileRebuildCount() > rebuilt);
    CHECK(!HasNav(fixture, Free));
}

} // namespace rocks::test::nav_instanced_mesh_change_tests_file
