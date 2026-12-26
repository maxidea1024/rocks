#include "../../PrefabEditor/Tests/PrefabPlacementTestScene.h"
#include "ScriptLevelPackageScene.h"

#include <Base/Compiler.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabSpawn.h>
#include <ScriptGame/ScriptRegistryBinder.h>

// prefab 안의 Sparks 클래스 끝단 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절): 편집
// host에 묶인 편집 World에서 Marker를 담은 prefab과 그것을 중첩한 prefab을 저장하고, 펼쳐 놓고,
// 복제하고, 쿠킹 원형을 게임 World에 놓는다. 펼치기·복제·쿠킹이 쓰는 임시 Registry는 TypeRegistry에
// 걸린 binder가 묶는다. binder가 없으면 WrongContext다.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
using namespace rocks::test::script_level_package;
using rocks::asset_test::FixedId;
using rocks::prefab_placement_test::EditorSide;
using rocks::prefab_placement_test::EntityOf;
using rocks::prefab_placement_test::PlacementScene;
using rocks::test::script_world::Logs;

namespace script_prefab_tests_file {

namespace {

constexpr uint64 MarkerPrefabId = 5741;
constexpr const char* MarkerPrefabPath = "/Game/Prefabs/Marker";
constexpr uint64 HolderPrefabId = 5742;
constexpr const char* HolderPrefabPath = "/Game/Prefabs/MarkerHolder";
constexpr uint64 HolderCopyId = 5743;
constexpr const char* HolderCopyPath = "/Game/Prefabs/MarkerHolderCopy";
constexpr uint64 EditSalt = 21;
constexpr uint64 GameSalt = 22;
// 중첩 자리와 놓은 자리다.
constexpr Guid NestedSlot{0x53505246ull, 1};
constexpr Guid PlacedSlot{0x53505246ull, 2};
constexpr Guid CopySlot{0x53505246ull, 3};
// 중첩한 자리에서 바꾼 Gain 값이다(override).
constexpr int64 NestedGain = 29;

// Marker 필드가 (score, gain, seeded)인지 본다.
bool MarkerHolds(World& world, ObjectHandle marker, int64 score, int64 gain,
                 int64 seeded) noexcept {
    if (marker.IsNull()) {
        return FailWith("marker", "missing");
    }

    return (ReadInt(world, marker, MarkerScoreId) == score &&
            ReadInt(world, marker, MarkerGainId) == gain &&
            ReadInt(world, marker, MarkerSeededId) == seeded) ||
           FailWith("marker", "values");
}

// 프로그램·배치 장면·편집 host·편집 World 한 벌이다. binder는 Hang이 건다.
struct ScriptPrefabScene {
    explicit ScriptPrefabScene(const char* tag) noexcept
        : program(compileTypes, tag, MarkerV1, MarkerManifest, OtherV1), scene(tag) {
        if (!compileTypes.prepared || !program.written || !scene.ready ||
            !RegisterScriptWorldTypes(scene.env.modules)) {
            return;
        }

        auto madeHost = UniquePtr<OpenedHost>::TryMake(Alloc(), Alloc(), program.ListPath());
        auto madeBinder = UniquePtr<ScriptRegistryBinder>::TryMake(
            Alloc(), Alloc(), scene.env.types, ScriptRegistryContext{});
        if (!madeHost || !madeHost.Value()->ready || !madeBinder) {
            return;
        }

        host = Move(madeHost.Value());
        binder = Move(madeBinder.Value());
        if (!binder->SetHost(&host->host)) {
            return;
        }

        subsystems[0] = ScriptWorldSubsystem::Type();
        scene.worldNames = &scene.env.names;
        scene.worldSubsystems = Span<const WorldSubsystemType>(subsystems, 1);
        scene.worldOuter = {&FindScripts, &host->host};
        auto madeSide = UniquePtr<EditorSide>::TryMake(Alloc(), scene);
        if (!madeSide) {
            return;
        }

        side = Move(madeSide.Value());
        ready = side->Start(EditSalt) && side->Open().IsOk() &&
                host->host.Session().BoundWorld() == side->world.Get() &&
                NewPrefab(MarkerPrefabId, MarkerPrefabPath) &&
                NewPrefab(HolderPrefabId, HolderPrefabPath);
    }

    ~ScriptPrefabScene() {
        CloseEditor();
        if (binder) {
            CHECK(binder->SetHost(nullptr));
        }

        host.Reset();
        binder.Reset();
    }

    ScriptPrefabScene(const ScriptPrefabScene&) = delete;
    ScriptPrefabScene& operator=(const ScriptPrefabScene&) = delete;

    Allocator& Alloc() noexcept {
        return scene.env.allocator;
    }

    World& Edit() noexcept {
        return *side->world;
    }

    // 편집 World를 닫고 session에서 뗀다.
    void CloseEditor() noexcept {
        if (!side) {
            return;
        }

        side->sync.Reset();
        side->placements.Reset();
        side->prefabs.Reset();
        if (side->world.Get() != nullptr) {
            CHECK(side->world->Shutdown().IsOk());
            if (host->host.Session().BoundWorld() == side->world.Get()) {
                CHECK(host->host.Session().EndWorld(*side->world, ScriptWorldEnd::Travel).IsOk());
            }

            side->world.Reset();
        }

        side.Reset();
    }

    bool NewPrefab(uint64 id, const char* path) noexcept {
        auto logical = ParseLogicalPath(Alloc(), path);
        return logical &&
               scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))
                   .IsOk();
    }

    Result<void> Save(uint64 id, Span<const PrefabInstanceId> nested,
                      Span<const ObjectHandle> roots) noexcept {
        if (auto settled = Edit().Settle(); !settled) {
            return Result<void>::Failure(settled.Error());
        }

        PrefabSaveInput input;
        input.roots = roots;
        input.prefabs = side->prefabs.Get();
        input.nested = nested;
        auto saved =
            SavePrefab(Alloc(), *scene.set, scene.lock, *side->world, input, FixedId(id), nullptr);
        return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
    }

    // 값을 쓴 Marker 하나를 담은 prefab을 저장하고 그 NodeGuid를 markerNode에 둔다.
    bool SaveMarkerPrefab() noexcept {
        SpawnParams params;
        params.level = side->level;
        auto marker = Edit().SpawnActor(MarkerType, params);
        if (!marker || !WriteInt(Edit(), marker.Value(), MarkerScoreId, AuthoredScore) ||
            !WriteInt(Edit(), marker.Value(), MarkerGainId, AuthoredGain) ||
            !WriteInt(Edit(), marker.Value(), MarkerSeededId, AuthoredSeeded)) {
            return FailWith("author", "marker");
        }

        markerNode = EntityOf(Edit(), marker.Value());
        const ObjectHandle roots[] = {marker.Value()};
        auto saved = Save(MarkerPrefabId, {}, roots);
        return saved.IsOk() || FailWith("save marker", ErrorCodeName(saved.Error()));
    }

    // Marker prefab을 중첩하고 그 자리의 Gain을 바꾼 prefab을 저장한다.
    bool SaveHolderPrefab() noexcept {
        auto nested = Place(NestedSlot, MarkerPrefabId);
        if (!nested) {
            return FailWith("nest", ErrorCodeName(nested.Error()));
        }

        auto marker = FindPrefabNode(*side->prefabs, nested.Value(), markerNode);
        if (!marker || !WriteInt(Edit(), marker.Value(), MarkerGainId, NestedGain)) {
            return FailWith("nest", "override");
        }

        const PrefabInstanceId ids[] = {nested.Value()};
        auto saved = Save(HolderPrefabId, ids, {});
        return saved.IsOk() || FailWith("save holder", ErrorCodeName(saved.Error()));
    }

    Result<PrefabInstanceId> Place(const Guid& slot, uint64 asset) noexcept {
        PrefabPlacement placement(Alloc());
        placement.instanceGuid = slot;
        if (!placement.prefab.TryAssign(FixedId(asset), StringView())) {
            return Result<PrefabInstanceId>::Failure(ErrorCode::OutOfMemory);
        }

        // 지금 판에 놓은 것으로 기록한다(편집기의 놓기와 같다).
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side->source);
        auto archetype = archetypes.resolve(FixedId(asset), nullptr, archetypes.user);
        if (!archetype) {
            return Result<PrefabInstanceId>::Failure(archetype.Error());
        }

        placement.baseRevision = archetype.Value().archetype->ResolvedRevision();
        return SpawnPrefabPlacement(*side->placements, side->level, placement);
    }

    // 놓은 holder 인스턴스 안의 Marker다(없으면 null).
    ObjectHandle NestedMarker(PrefabInstanceId placed) noexcept {
        const Guid path[] = {NestedSlot};
        auto found = FindPrefabNode(*side->prefabs, placed, path, markerNode);
        return found ? found.Value() : ObjectHandle{};
    }

    // asset의 편집기 원형을 쿠킹 원형으로 다시 쓴다(쿠커와 같은 함수).
    Result<void> Flatten(uint64 asset, PrefabCookedArchetype& out) noexcept {
        const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(side->source);
        auto editor = archetypes.resolve(FixedId(asset), nullptr, archetypes.user);
        if (!editor) {
            return Result<void>::Failure(editor.Error());
        }

        const PrefabResolveSources sources = MakeEditorPrefabResolveSources(side->source);
        auto revision =
            ComputePrefabCookedRevision(sources, Alloc(), scene.env.types, FixedId(asset));
        if (!revision) {
            return Result<void>::Failure(revision.Error());
        }

        return CookPrefabArchetype(Alloc(), scene.env.types, &scene.env.names,
                                   *editor.Value().archetype, revision.Value(), out);
    }

    PackageTypes compileTypes;
    PackageProgram program;
    PlacementScene scene;
    UniquePtr<OpenedHost> host;
    UniquePtr<ScriptRegistryBinder> binder;
    WorldSubsystemType subsystems[1];
    UniquePtr<EditorSide> side;
    Guid markerNode{};
    bool ready = false;
};

} // namespace

// Marker prefab은 중첩이 없어 binder 없이도 저장되고 놓인다(놓는 World가 session에 묶여 있다).
// 중첩한 prefab은 펼칠 때 임시 Registry에 Marker를 만드므로 binder가 없으면 WrongContext로
// 거부하고, 걸면 저장한 값과 자리에서 바꾼 값을 지닌 채 놓인다. Transient 값은 초기값으로 돌아온다.
TEST(ScriptPrefab_NestedPrefabsExpandWithBinder) {
    Logs logs;
    ScriptPrefabScene prefabs("script-prefab-nested");
    REQUIRE(prefabs.ready);
    REQUIRE(prefabs.SaveMarkerPrefab());
    REQUIRE(prefabs.SaveHolderPrefab());
    CHECK(LogCountsAre(logs, 0, 0));

    CHECK(prefabs.Place(PlacedSlot, HolderPrefabId).Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("can only be made in the World its script session is bound to"));

    REQUIRE(prefabs.binder->Install());
    auto placed = prefabs.Place(PlacedSlot, HolderPrefabId);
    REQUIRE(placed);
    CHECK(prefabs.binder->BoundCount() == 0);
    CHECK(MarkerHolds(prefabs.Edit(), prefabs.NestedMarker(placed.Value()), AuthoredScore,
                      NestedGain, SeededInitial));
}

// 복제는 본문과 중첩 override를 임시 Registry에서 다시 매긴다. 사본도 같은 값으로 놓인다.
TEST(ScriptPrefab_DuplicateKeepsScriptValues) {
    Logs logs;
    ScriptPrefabScene prefabs("script-prefab-duplicate");
    REQUIRE(prefabs.ready);
    REQUIRE(prefabs.binder->Install());
    REQUIRE(prefabs.SaveMarkerPrefab());
    REQUIRE(prefabs.SaveHolderPrefab());
    auto path = ParseLogicalPath(prefabs.Alloc(), HolderCopyPath);
    REQUIRE(path && prefabs.scene.set->Duplicate(FixedId(HolderPrefabId), path.Value(),
                                                 FixedId(HolderCopyId), prefabs.scene.lock));
    auto placed = prefabs.Place(CopySlot, HolderCopyId);
    REQUIRE(placed);
    CHECK(MarkerHolds(prefabs.Edit(), prefabs.NestedMarker(placed.Value()), AuthoredScore,
                      NestedGain, SeededInitial));

    // 본문에 Marker가 든 prefab은 복제 hook이 본문을 임시 Registry에 다시 쓴다.
    auto bodyPath = ParseLogicalPath(prefabs.Alloc(), "/Game/Prefabs/MarkerCopy");
    REQUIRE(bodyPath);
    REQUIRE(prefabs.scene.set->Duplicate(FixedId(MarkerPrefabId), bodyPath.Value(),
                                         FixedId(HolderCopyId + 1), prefabs.scene.lock));
    REQUIRE(prefabs.Place(PlacedSlot, HolderCopyId + 1));
    CHECK(prefabs.binder->BoundCount() == 0);
    CHECK(LogCountsAre(logs, 0, 0));
}

// 쿠킹 평탄화도 binder가 묶는다(없으면 WrongContext). 쿠킹 원형을 게임 host가 묶은 게임 World에
// 놓으면 Marker가 저장·override 값을 지닌다.
TEST(ScriptPrefab_CookedArchetypeSpawnsInGame) {
    Logs logs;
    ScriptPrefabScene prefabs("script-prefab-cooked");
    REQUIRE(prefabs.ready);
    REQUIRE(prefabs.binder->Install());
    REQUIRE(prefabs.SaveMarkerPrefab());
    REQUIRE(prefabs.SaveHolderPrefab());
    PrefabCookedArchetype cooked(prefabs.Alloc());
    REQUIRE(prefabs.Flatten(HolderPrefabId, cooked));
    CHECK(prefabs.binder->BoundCount() == 0);
    CHECK(LogCountsAre(logs, 0, 0));
    REQUIRE(prefabs.scene.env.types.SetTemporaryRegistryBinder(nullptr));
    PrefabCookedArchetype refused(prefabs.Alloc());
    CHECK(prefabs.Flatten(HolderPrefabId, refused).Error() == ErrorCode::WrongContext);
    REQUIRE(prefabs.scene.env.types.SetTemporaryRegistryBinder(prefabs.binder.Get()));

    // 편집 World를 닫으면 같은 host가 게임 World를 묶는다.
    prefabs.CloseEditor();
    UniquePtr<World> game = prefabs.scene.MakeWorld("ScriptPrefabGame", GameSalt, WorldKind::Game);
    REQUIRE(game.Get() != nullptr);
    REQUIRE(prefabs.host->host.Session().BoundWorld() == game.Get());
    {
        PrefabArchetypeCache cache(prefabs.Alloc());
        PrefabWorldDesc desc;
        desc.world = game.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Cooked;
        auto gamePrefabs = PrefabWorld::Create(prefabs.Alloc(), desc);
        REQUIRE(gamePrefabs);
        SpawnPrefabParams params;
        params.level = game->PersistentLevel();
        auto spawned = SpawnPrefabArchetype(*gamePrefabs.Value(), cooked.archetype, params);
        REQUIRE(spawned);
        REQUIRE(spawned.Value().actors.Size() == 1);
        CHECK(MarkerHolds(*game, spawned.Value().actors[0], AuthoredScore, NestedGain,
                          SeededInitial));
    }

    CHECK(game->Shutdown().IsOk());
    if (prefabs.host->host.Session().BoundWorld() == game.Get()) {
        CHECK(prefabs.host->host.Session().EndWorld(*game, ScriptWorldEnd::Travel).IsOk());
    }

    game.Reset();
}

} // namespace script_prefab_tests_file
#endif
