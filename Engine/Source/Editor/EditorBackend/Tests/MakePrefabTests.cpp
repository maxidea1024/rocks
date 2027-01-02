#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/MakePrefab.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/Event.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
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
