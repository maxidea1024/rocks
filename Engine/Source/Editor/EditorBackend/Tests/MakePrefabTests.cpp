#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/MakePrefab.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/Event.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <WorldTestFixtures/EntityReferenceFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>

// 레벨에서 고른 Actor로 prefab을 만드는 시험이다(Docs/Design/Prefab/42-Pf10gMakePrefab.ko.md).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace make_prefab_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::CommandHeader;
using editor::CommandResult;
using editor::FindPlacedPrefab;
using editor::MakePrefabFailure;
using editor::MakePrefabFromActorsRecorded;
using editor::MakePrefabRefusal;
using editor::MakePrefabRequest;
using editor::PlacePrefabsRecorded;
using editor::PrefabPivotKind;
using editor::TransactionScope;
using world_fixture::EntityReferenceProbeComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::PrefabEventComponent;

namespace {

constexpr StringView CampPath = "/Game/Props/Camp";
// 자리 비교의 허용 오차(cm)다.
constexpr double PlaceTolerance = 1.0e-3;

bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
    return math::Abs(left.x - right.x) <= PlaceTolerance &&
           math::Abs(left.y - right.y) <= PlaceTolerance &&
           math::Abs(left.z - right.z) <= PlaceTolerance;
}

// sender의 이벤트를 receiver의 함수에 연결한다.
bool Connect(World& world, ObjectHandle sender, ObjectHandle receiver) noexcept {
    auto function =
        world.Objects().Types().FindFunctionByName(ObjectTypeIdOf<PrefabEventComponent>(), "Add");
    if (!function) {
        return false;
    }

    const Guid id = function.Value().Schema().id;
    auto bound =
        world.With<PrefabEventComponent>(sender, [&](PrefabEventComponent& value) noexcept {
            return value.fired.TryBind(world.Objects(), world.Access(), receiver, id).IsOk();
        });
    return bound && bound.Value();
}

struct MakeScene : EditScene {
    using EditScene::EditScene;

    ObjectHandle SpawnPlain(const Vec3d& location) noexcept {
        SpawnParams params;
        params.level = Level();
        auto spawned = GetWorld().SpawnActor<SubobjectActor>(params);
        if (!spawned) {
            return {};
        }

        auto moved = GetWorld().With<SceneComponent>(
            RootOf(spawned.Value()),
            [&](SceneComponent& value) noexcept { return value.SetRelativeLocation(location); });
        return moved ? spawned.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = GetWorld().With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    Vec3d LocationOf(ObjectHandle actor) noexcept {
        auto location = GetWorld().With<SceneComponent>(
            RootOf(actor), [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d(-1.0, -1.0, -1.0);
    }

    bool HasActorAt(const Guid& key, const Vec3d& location) noexcept {
        for (const ObjectHandle actor : ActorsOf(key)) {
            if (IsNear(LocationOf(actor), location)) {
                return true;
            }
        }

        return false;
    }

    // Transaction 하나 안에서 만든다.
    Result<Guid> Make(Span<const ObjectHandle> actors,
                      PrefabPivotKind pivot = PrefabPivotKind::BottomCenter,
                      StringView path = CampPath) noexcept {
        TransactionScope scope(History(), "Make prefab");
        return MakeOpen(actors, pivot, path);
    }

    Result<Guid> MakeOpen(Span<const ObjectHandle> actors, PrefabPivotKind pivot,
                          StringView path) noexcept {
        MakePrefabRequest request;
        request.actors = actors;
        request.path = path;
        request.pivot = pivot;
        request.pivotActor = actors.IsEmpty() ? ObjectHandle{} : actors[0];
        return MakePrefabFromActorsRecorded(expanded.group.base.session, History(), GetWorld(),
                                            request, &failure);
    }

    bool IsFree(StringView path) noexcept {
        editor::AssetOperationReport report(env.allocator);
        auto free = expanded.group.base.session.IsPathAvailable(path, report);
        return free && free.Value();
    }

    bool Reopen() noexcept {
        return expanded.SaveSettled() && expanded.levels->Close(true) &&
               expanded.levels->Open(FixedId(GroupLevelId)).IsOk();
    }

    MakePrefabFailure failure;
};

} // namespace

// 부모와 자식 Actor가 새 인스턴스가 되고 자리는 그대로다. 밖의 참조는 새 노드로 옮겨 가고, undo는
// 원래 handle을 되살린다.
TEST(MakePrefab_ReplacesActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const Vec3d parentAt(300.0, 20.0, 50.0);
    const Vec3d childAt(340.0, 20.0, 90.0);
    const ObjectHandle parent = scene.SpawnPlain(parentAt);
    const ObjectHandle child = scene.SpawnPlain(Vec3d(40.0, 0.0, 40.0));
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !child.IsNull() && !outside.IsNull());
    REQUIRE(world.With<SceneComponent>(scene.RootOf(child), [&](SceneComponent& value) noexcept {
        return value.AttachTo(scene.RootOf(parent));
    }));
    REQUIRE(IsNear(scene.LocationOf(child), childAt));
    const ObjectHandle probe = scene.AddProbe(outside, parent);
    const ObjectHandle inner = scene.AddProbe(child, parent);
    REQUIRE(!probe.IsNull() && !inner.IsNull());
    const usize before = scene.PlacedCount();

    // 자식은 고르지 않아도 함께 든다.
    const ObjectHandle chosen[] = {parent};
    auto made = scene.Make(chosen, PrefabPivotKind::Actor);
    REQUIRE(made);
    const Guid key = made.Value();
    CHECK(scene.failure.refusal == MakePrefabRefusal::None);
    CHECK(!scene.IsFree(CampPath));
    CHECK(scene.PlacedCount() == before + 1);
    CHECK(!scene.IsAlive(parent) && !scene.IsAlive(child));
    CHECK(scene.ActorsOf(key).Size() == 2);
    CHECK(scene.HasActorAt(key, parentAt));
    CHECK(scene.HasActorAt(key, childAt));
    const ObjectHandle moved = scene.Pointed(probe);
    CHECK(FindPlacedPrefab(world, moved).key == key);
    CHECK(IsNear(scene.LocationOf(moved), parentAt));
    const auto placed = FindPlacedPrefab(world, moved);
    CHECK(IsNear(placed.transform.translation, parentAt));

    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(parent) && scene.IsAlive(child));
    CHECK(scene.PlacedCount() == before);
    CHECK(scene.Pointed(probe) == parent);
    CHECK(scene.Pointed(inner) == parent);
    CHECK(IsNear(scene.LocationOf(child), childAt));
    // 에셋은 에셋의 기록이 맡는다.
    CHECK(!scene.IsFree(CampPath));

    REQUIRE(scene.History().Redo());
    CHECK(!scene.IsAlive(parent));
    CHECK(scene.PlacedCount() == before + 1);
    CHECK(FindPlacedPrefab(world, scene.Pointed(probe)).key == key);

    REQUIRE(scene.Reopen());
    CHECK(scene.PlacedCount() == before + 1);
    CHECK(scene.HasActorAt(key, parentAt));
    CHECK(scene.HasActorAt(key, childAt));
}

// 고른 인스턴스는 중첩으로 들어간다. 인스턴스 안의 참조도 그대로다.
TEST(MakePrefab_NestsPlacedInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    World& world = scene.GetWorld();
    Guid pair;
    const PrefabPlace place[] = {PlaceAt(PairPrefabId, 50.0)};
    {
        TransactionScope scope(scene.History(), "Place");
        REQUIRE(PlacePrefabsRecorded(scene.History(), world, scene.Level(), place,
                                     Span<Guid>(&pair, 1)));
    }

    const ObjectHandle plain = scene.SpawnPlain(Vec3d(200.0, 0.0, 0.0));
    REQUIRE(!plain.IsNull());
    const Array<ObjectHandle> nested = scene.ActorsOf(pair);
    REQUIRE(nested.Size() == 2);
    const usize before = scene.PlacedCount();
    const ObjectHandle chosen[] = {plain, nested[0]};
    auto made = scene.Make(chosen);
    REQUIRE(made);
    CHECK(scene.PlacedCount() == before);
    CHECK(scene.ActorsOf(pair).IsEmpty());
    CHECK(scene.ActorsOf(made.Value()).Size() == 3);
    CHECK(scene.HasActorAt(made.Value(), Vec3d(200.0, 0.0, 0.0)));
    CHECK(scene.HasActorAt(made.Value(), Vec3d(50.0, 0.0, 0.0)));

    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(plain));
    CHECK(scene.ActorsOf(pair).Size() == 2);
    CHECK(scene.ActorsOf(made.Value()).IsEmpty());
}

// 거부하면 에셋도 레벨도 그대로다.
TEST(MakePrefab_RefusalsChangeNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !outside.IsNull());
    const ObjectHandle chosen[] = {actor};
    const usize before = scene.PlacedCount();
    const auto unchanged = [&]() noexcept {
        CHECK(scene.IsFree(CampPath));
        CHECK(scene.IsAlive(actor));
        CHECK(scene.PlacedCount() == before);
        CHECK(scene.failure.asset == AssetId{});
    };

    CHECK(!scene.Make({}));
    CHECK(scene.failure.refusal == MakePrefabRefusal::Empty);
    unchanged();

    // 열린 Transaction이 없다.
    CHECK(scene.MakeOpen(chosen, PrefabPivotKind::BottomCenter, CampPath).Error() ==
          ErrorCode::InvalidArgument);
    unchanged();

    // 고른 것이 밖을 가리킨다.
    const ObjectHandle probe = scene.AddProbe(actor, outside);
    REQUIRE(!probe.IsNull());
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::OutsideReference);
    unchanged();
    REQUIRE(EditScene::Point(world, probe, ObjectHandle{}));

    // 밖의 이벤트가 고른 것에 연결돼 있다.
    auto sender = world.AddComponent<PrefabEventComponent>(outside);
    auto receiver = world.AddComponent<PrefabEventComponent>(actor);
    REQUIRE(sender && receiver);
    REQUIRE(Connect(world, sender.Value(), receiver.Value()));
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::FixedReference);
    CHECK(scene.failure.object == sender.Value());
    unchanged();
}

// 밖의 SoftEntityId도 새 인스턴스의 Actor를 가리키고, undo하면 원래 값이다. 안에서 밖을 가리키는
// 값은 거부한다.
TEST(MakePrefab_MovesEntityIds) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !outside.IsNull());
    auto outer = world.AddComponent<EntityReferenceProbeComponent>(outside);
    auto inner = world.AddComponent<EntityReferenceProbeComponent>(actor);
    REQUIRE(outer && inner);
    const auto point = [&](ObjectHandle probe, const Guid& entity) noexcept {
        return world.With<EntityReferenceProbeComponent>(
            probe,
            [&](EntityReferenceProbeComponent& value) noexcept { value.target.entity = entity; });
    };
    const auto pointed = [&](ObjectHandle probe) noexcept {
        auto read = world.With<EntityReferenceProbeComponent>(
            probe,
            [](EntityReferenceProbeComponent& value) noexcept { return value.target.entity; });
        return read ? read.Value() : Guid{};
    };
    const Guid before = world.GetEntityId(actor);
    REQUIRE(point(outer.Value(), before));
    REQUIRE(point(inner.Value(), world.GetEntityId(outside)));
    const ObjectHandle chosen[] = {actor};
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::OutsideReference);
    CHECK(pointed(outer.Value()) == before);

    REQUIRE(point(inner.Value(), before));
    auto made = scene.Make(chosen);
    REQUIRE(made);
    const Array<ObjectHandle> placed = scene.ActorsOf(made.Value());
    REQUIRE(placed.Size() == 1);
    CHECK(pointed(outer.Value()) == world.GetEntityId(placed[0]));
    CHECK(!(pointed(outer.Value()) == before));
    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    CHECK(pointed(outer.Value()) == before);
    CHECK(pointed(inner.Value()) == before);
}

// 고른 Actor가 모두 같은 폴더에 있으면 새 인스턴스도 그 폴더에 든다.
TEST(MakePrefab_KeepsCommonFolder) {
    for (const bool shared : {true, false}) {
        AssetEnv env;
        REQUIRE(env.Ready());
        MakeScene scene(env);
        REQUIRE(scene.Start());
        World& world = scene.GetWorld();
        const ObjectHandle left = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
        const ObjectHandle right = scene.SpawnPlain(Vec3d(200.0, 0.0, 0.0));
        REQUIRE(!left.IsNull() && !right.IsNull());
        const Guid folder{0x464f4c44ull, 1};
        const auto set = [&](ObjectHandle actor) noexcept {
            return world.With<Actor>(actor,
                                     [&](Actor& value) noexcept { value.SetFolderId(folder); });
        };
        REQUIRE(set(left));
        REQUIRE(!shared || set(right));
        const ObjectHandle chosen[] = {left, right};
        auto made = scene.Make(chosen);
        REQUIRE(made);
        const Array<ObjectHandle> placed = scene.ActorsOf(made.Value());
        REQUIRE(placed.Size() == 2);
        CHECK(FindPlacedPrefab(world, placed[0]).folder == (shared ? folder : Guid{}));
    }
}

// 밖의 부모가 만든 기울임은 저장할 수 없다.
TEST(MakePrefab_RefusesShear) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle parent = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    const ObjectHandle child = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !child.IsNull());
    REQUIRE(world.With<SceneComponent>(scene.RootOf(child), [&](SceneComponent& value) noexcept {
        return value.AttachTo(scene.RootOf(parent));
    }));
    REQUIRE(world.With<SceneComponent>(scene.RootOf(child), [](SceneComponent& value) noexcept {
        return value.SetRelativeRotation(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion());
    }));
    REQUIRE(world.With<SceneComponent>(scene.RootOf(parent), [](SceneComponent& value) noexcept {
        return value.SetRelativeScale(Vec3d(3.0, 1.0, 1.0));
    }));
    const ObjectHandle chosen[] = {child};
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::Shear);
    CHECK(scene.failure.object == child);
    CHECK(scene.IsFree(CampPath));
    CHECK(scene.IsAlive(child));
}

TEST(MakePrefab_RefusesReadOnlyLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.expanded.group.base.session.Packages().MarkWriteProtected(FixedId(GroupLevelId)));
    REQUIRE(scene.expanded.levels->IsReadOnly());
    const ObjectHandle chosen[] = {actor};
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::ReadOnlyLevel);
    CHECK(scene.IsFree(CampPath));
    CHECK(scene.IsAlive(actor));
}

// 지형의 높이나 칠한 식생처럼 값이 아닌 편집 데이터가 있으면 거부한다. prefab은 그것을 담지 못해
// 조용히 사라지기 때문이다. 데이터가 비어 있으면 만든다.
TEST(MakePrefab_RefusesNativeEditData) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    auto payload = world.AddComponent<NativePayloadComponent>(actor);
    REQUIRE(payload);
    const auto setEmpty = [&](bool empty) noexcept {
        return world.With<NativePayloadComponent>(
            payload.Value(),
            [&](NativePayloadComponent& value) noexcept { value.writeEmpty = empty; });
    };
    const usize before = scene.PlacedCount();
    REQUIRE(setEmpty(false));
    const ObjectHandle chosen[] = {actor};
    CHECK(scene.Make(chosen).Error() == ErrorCode::Unsupported);
    CHECK(scene.failure.refusal == MakePrefabRefusal::NativeData);
    CHECK(scene.failure.asset == AssetId{});
    CHECK(scene.IsFree(CampPath));
    CHECK(scene.IsAlive(actor) && scene.IsAlive(payload.Value()));
    CHECK(scene.PlacedCount() == before);

    REQUIRE(setEmpty(true));
    CHECK(scene.Make(chosen));
    CHECK(scene.PlacedCount() == before + 1);
}

// 더한 Component를 이름 경로로 가리키던 밖의 값은 새 인스턴스의 같은 Component로 풀린다.
TEST(MakePrefab_KeepsAddedComponentPath) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !outside.IsNull());
    auto added = world.AddComponent<PrefabEventComponent>(actor);
    auto probe = world.AddComponent<EntityReferenceProbeComponent>(outside);
    REQUIRE(added && probe);
    auto ref = world.MakeEntityRef(env.allocator, added.Value(), scene.Level());
    REQUIRE(ref);
    REQUIRE(!ref.Value().subPath.IsEmpty());
    REQUIRE(world.With<EntityReferenceProbeComponent>(
        probe.Value(), [&](EntityReferenceProbeComponent& value) noexcept {
            return value.target.Assign(ref.Value());
        }));
    const auto pointed = [&]() noexcept {
        auto read = world.With<EntityReferenceProbeComponent>(
            probe.Value(), [&](EntityReferenceProbeComponent& value) noexcept {
                return value.target.ToRef(env.allocator);
            });
        return read ? world.Resolve(read.Value(), scene.Level()) : ObjectHandle{};
    };
    REQUIRE(pointed() == added.Value());

    const ObjectHandle chosen[] = {actor};
    auto made = scene.Make(chosen);
    REQUIRE(made);
    const Array<ObjectHandle> placed = scene.ActorsOf(made.Value());
    REQUIRE(placed.Size() == 1);
    const ObjectHandle fresh = pointed();
    REQUIRE(!fresh.IsNull());
    CHECK(!(fresh == added.Value()));
    CHECK(world.GetOwningActor(fresh) == placed[0]);
    CHECK(world.With<PrefabEventComponent>(fresh, [](PrefabEventComponent&) noexcept {}));

    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    CHECK(pointed() == added.Value());
}

// 에셋을 만든 뒤 레벨을 바꾸다가 실패하면 레벨은 처음 그대로이고, 남은 에셋을 알려 준다.
TEST(MakePrefab_FailureAfterAssetRestoresLevel) {
    // 시도마다 에셋이 하나씩 남아 느려지므로 할당을 고르게 건너뛰며 본다.
    constexpr uint64 SampleCount = 128;
    // failing이 env보다 오래 산다. 레벨 세션이 둘 다 쓴다.
    SystemAllocator system;
    test::NFailAllocator failing(system);
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start(&failing));
    World& world = scene.GetWorld();
    const Vec3d place(100.0, 20.0, 30.0);
    const ObjectHandle actor = scene.SpawnPlain(place);
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !outside.IsNull());
    const ObjectHandle probe = scene.AddProbe(outside, actor);
    REQUIRE(!probe.IsNull());
    const ObjectHandle chosen[] = {actor};
    const usize before = scene.PlacedCount();
    const usize steps = scene.History().UndoCount();
    const auto isRestored = [&]() noexcept {
        return scene.IsAlive(actor) && scene.PlacedCount() == before &&
               scene.Pointed(probe) == actor && IsNear(scene.LocationOf(actor), place);
    };

    // 실패 없이 한 번 만들어 할당 수를 잰다.
    uint64 total = 0;
    {
        TransactionScope scope(scene.History(), "Make prefab");
        failing.DisableFailure();
        REQUIRE(scene.MakeOpen(chosen, PrefabPivotKind::BottomCenter, CampPath));
        total = failing.Attempts();
    }

    REQUIRE(total > 0);
    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    REQUIRE(isRestored());

    // 마지막 할당부터 거꾸로, 에셋을 만들기 전의 실패가 나올 때까지 본다.
    const uint64 stride = total / SampleCount + 1;
    usize failures = 0;
    for (uint64 attempt = total; attempt > 0; attempt -= math::Min(attempt, stride)) {
        // 만든 에셋은 실패해도 남으므로 시도마다 다른 경로를 쓴다.
        StringBuilder<64> path(env.allocator);
        REQUIRE(path.TryAppendFormat("{}{}", CampPath, attempt));
        bool made = false;
        {
            TransactionScope scope(scene.History(), "Make prefab");
            failing.FailOnAttempt(attempt);
            made = scene.MakeOpen(chosen, PrefabPivotKind::BottomCenter, path.View()).IsOk();
            failing.DisableFailure();
        }

        if (!made) {
            REQUIRE(isRestored());
            if (scene.failure.asset == AssetId{}) {
                break;
            }

            ++failures;
            CHECK(!scene.IsFree(path.View()));
        }

        // 놓았다가 지운 기록이 남았어도 undo한 레벨은 같다.
        REQUIRE(world.Settle());
        if (scene.History().UndoCount() > steps) {
            REQUIRE(scene.History().Undo());
        }

        REQUIRE(isRestored());
    }

    CHECK(failures > 0);
}

// 이미 쓰는 경로면 레벨을 바꾸지 않는다.
TEST(MakePrefab_RefusesUsedPath) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    const ObjectHandle chosen[] = {actor};
    const usize before = scene.PlacedCount();
    CHECK(scene.Make(chosen, PrefabPivotKind::Center, PairPrefabPath).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.IsAlive(actor));
    CHECK(scene.PlacedCount() == before);
}

// 명령은 새 인스턴스를 고르고, undo 한 번이 원래 Actor와 선택을 되돌린다. 실패하면 선택도
// 그대로다.
TEST(MakePrefab_CommandSelectsInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MakeScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    const ObjectHandle actor = scene.SpawnPlain(Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle outside = scene.SpawnPlain(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull() && !outside.IsNull());
    auto& document = *scene.expanded.levels->Document();
    const ObjectHandle chosen[] = {actor};
    REQUIRE(document.Selection().Apply({editor::SelectionMode::Replace, chosen}));
    const auto isChosen = [&]() noexcept {
        const Span<const ObjectHandle> now = document.Selection().Elements();
        return now.Size() == 1 && now[0] == actor;
    };
    CommandHeader header;
    header.document = document.Id();
    MakePrefabRequest request;
    request.actors = document.Selection().Elements();
    request.path = CampPath;
    editor::WorldCommands& commands = scene.expanded.levels->StructureCommands();
    editor::EditorAssetSession& assets = scene.expanded.group.base.session;

    const ObjectHandle probe = scene.AddProbe(actor, outside);
    REQUIRE(!probe.IsNull());
    const CommandResult refused = commands.MakePrefab(header, assets, request, &scene.failure);
    CHECK(!refused.IsSuccess());
    CHECK(scene.failure.refusal == MakePrefabRefusal::OutsideReference);
    CHECK(isChosen());
    REQUIRE(EditScene::Point(world, probe, ObjectHandle{}));

    request.actors = document.Selection().Elements();
    const CommandResult made = commands.MakePrefab(header, assets, request, &scene.failure);
    REQUIRE(made.IsSuccess());
    const Guid key = FindPlacedPrefab(world, made.created).key;
    CHECK(!(key == Guid{}));
    CHECK(document.Selection().Elements().Size() == scene.ActorsOf(key).Size());

    REQUIRE(world.Settle());
    REQUIRE(scene.History().Undo());
    CHECK(scene.IsAlive(actor));
    CHECK(isChosen());
}

} // namespace make_prefab_tests_file

#endif
