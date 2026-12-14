#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"
#include "PrefabPlacementTestScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <LevelAssets/LevelLoader.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSubsystem.h>
#include <World/EntityRef.h>
#include <WorldBody/WorldBody.h>

// 게임 World 배치 펼치기 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 PF5e3):
// 편집기에서 배치와 펼친 Actor를 SoftEntityId로 가리키는 본문 Actor를 저장한 레벨을 쿠킹하고, Game
// World의 PrefabSubsystem·LevelLoader로 레벨 인스턴스 둘을 로드한다. 둘 다 펼치고 펼친 Actor의
// World 안 ID가 다르며 본문 값은 자기 인스턴스의 펼친 Actor로 풀린다. 장부 lease가 prefab 상주를
// 펼친 Actor 수명에 묶는다. 레벨과 prefab은 제품과 같은 처리기 묶음(prefab 배치 쿠커를 건 레벨
// 처리기 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절)으로 쿠킹한다. 펼친 노드를 가리키던 weak
// 값은 인스턴스마다 자기 펼친 객체로 되살아난다(14.8절 PF5f2).

namespace rocks::prefab_subsystem_tests_file {

using namespace prefab_placement_test;
using namespace prefab_level_cook_test;

namespace {

// 로드할 레벨 인스턴스 Guid다.
constexpr Guid NorthInstance{0x4e4f5254ull, 1};
constexpr Guid SouthInstance{0x534f5554ull, 1};
// 로드를 끝까지 돌리는 횟수 상한이다(Settle·Advance 한 번이 한 회).
constexpr uint32 MaxLoadRounds = 16;

// 결과 기록이다.
struct LoadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    LoadedLevel level;
};

LevelLoadCallback Record(Allocator& allocator, LoadRecord& record) noexcept {
    auto made =
        LevelLoadCallback::TryCreate(allocator, [&record](Result<LoadedLevel> loaded) noexcept {
            ++record.calls;
            record.error = loaded ? ErrorCode::None : loaded.Error();
            if (loaded) {
                record.level = Move(loaded.Value());
            }
        });
    return made ? Move(made.Value()) : LevelLoadCallback();
}

// 편집기에서 배치 하나와 그 펼친 Actor를 가리키는 SaveActor 하나를 둔 레벨을 저장한다. 펼친 Actor의
// 지역 Entity ID를 local에 둔다.
bool SaveEditorLevel(PlacementScene& scene, Guid& local) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    local = EntityOf(*side.world, side.ActorOf(placed.Value()));
    SpawnParams params;
    params.level = side.level;
    auto pointer = side.world->SpawnActor<SaveActor>(params);
    if (!pointer || local == Guid{} ||
        !side.world->With<SaveActor>(
            pointer.Value(), [&](SaveActor& value) noexcept { value.target.entity = local; })) {
        return false;
    }

    return side.Save().IsOk();
}

// 편집기에서 펼친 노드를 가리키는 참조 자리를 둔 레벨을 저장한다(Prefab 14.8절 PF5f2): SaveActor의
// probe가 펼친 Actor(single)·part(link.target)·EditorOnly 추가 노드(list[0] — 배치 override의
// 추가 Component)를 가리키고, EditorOnly 필드(editorWeak)와 EditorOnly Actor 아래 probe도 펼친
// Actor를 가리킨다. 쿠킹에 남는 행은 single·link.target 둘이다.
bool SaveReferencingLevel(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    if (!placed) {
        return false;
    }

    const ObjectHandle actor = side.ActorOf(placed.Value());
    const ObjectHandle part = PartOf(*side.world, actor);
    auto marker = side.world->AddComponent<EditorMarkerComponent>(actor);
    const ObjectHandle probe = SpawnProbe<SaveActor>(*side.world, side.level);
    const ObjectHandle editorProbe = SpawnProbe<EditorMarkerActor>(*side.world, side.level);
    if (actor.IsNull() || part.IsNull() || !marker || probe.IsNull() || editorProbe.IsNull()) {
        return false;
    }

    const ObjectHandle added = marker.Value();
    auto pointed = side.world->With<ExpandedReferenceProbe>(
        probe, [&](ExpandedReferenceProbe& value) noexcept {
            value.single = WeakObjectRef<Object>(actor);
            value.link.target = WeakObjectRef<Object>(part);
#if ROCKS_WITH_EDITOR_DATA
            value.editorWeak = WeakObjectRef<Object>(actor);
#endif
            return value.list.TryPushBack(WeakObjectRef<Object>(added)).IsOk();
        });
    auto editorPointed = side.world->With<ExpandedReferenceProbe>(
        editorProbe, [&](ExpandedReferenceProbe& value) noexcept {
            value.single = WeakObjectRef<Object>(actor);
        });
    return pointed && pointed.Value() && editorPointed && side.Save().IsOk();
}

// PrefabSubsystem에 의존하는 시험 Subsystem이다: Initialize 안에서 BindManager를 부른다
// (EngineAssetsSubsystem이 있을 때 PrefabSubsystem::Initialize가 붙는 것과 같은 HookScope 경로 —
// 실제 EngineAssetsSubsystem 갈래는 이 Subsystem으로 흉내 낸다). bindTarget이 null이면 붙지 않는다.
AssetManager* bindTarget = nullptr;
ErrorCode bindResult = ErrorCode::None;

class BinderSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        if (bindTarget == nullptr) {
            return Result<void>::Success();
        }

        PrefabSubsystem* prefabs = world.GetSubsystem<PrefabSubsystem>();
        auto bound = prefabs == nullptr ? Result<void>::Failure(ErrorCode::NotFound)
                                        : prefabs->BindManager(*bindTarget);
        bindResult = bound ? ErrorCode::None : bound.Error();
        return Result<void>::Success();
    }
};

const SubsystemKey BinderDependencies[] = {SubsystemKeyOf<PrefabSubsystem>()};

// 붙기 실패를 만드는 묶음이다(World 장부·PrefabPlacement 배치 hook을 먼저 차지한다).
void NoRelease(ObjectHandle, uint32, uint32, void*) noexcept {
}

Result<uint32> NoSpawn(World&, ObjectHandle, Span<const uint32> elements, void*) noexcept {
    return Result<uint32>::Success(static_cast<uint32>(elements.Size()));
}

// 쿠킹 레벨·프리팹을 올린 AssetManager와 LevelLoader·PrefabSubsystem을 가진 Game World다.
struct GameScene {
    explicit GameScene(PlacementScene& owner) noexcept
        : scene(owner), level(owner.env.allocator), sidecar(owner.env.allocator),
          prefab(owner.env.allocator), prefabSidecar(owner.env.allocator),
          extraPrefabs(owner.env.allocator), extraPackages(owner.env.allocator),
          extraSidecars(owner.env.allocator), rig(owner.env), io(owner.env.allocator) {
    }

    ~GameScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        bindTarget = nullptr;
    }

    // 레벨과 prefab을 제품 처리기 묶음으로 쿠킹한다. prefabFlattenVersion이 기본 판과 다르면
    // prefab만 그 판의 둘째 처리기로 다시 쿠킹한다(레벨 배치 기록의 쿠킹 키와 어긋난다).
    bool Cook(uint32 prefabFlattenVersion) noexcept {
        Allocator& allocator = scene.env.allocator;
        CookRig cook(allocator, scene.env.types);
        CookOutput prefabOut(allocator);
        CookOutput levelOut(allocator);
        if (!cook.ready || !CookAsset(scene, cook.prefab, PrefabId, prefabOut) ||
            !CookAsset(scene, cook.level, LevelId, levelOut) ||
            !level.TryAppend(levelOut.sink.Bytes()) ||
            !sidecar.TryAppend(levelOut.sidecar.Bytes())) {
            return false;
        }

        // 노드 view가 가리키므로 먼저 칸을 다 만든다(뒤에 다시 잡지 않는다).
        if (!extraPackages.TryReserve(extraPrefabs.Size()) ||
            !extraSidecars.TryReserve(extraPrefabs.Size())) {
            return false;
        }

        for (const uint64 id : extraPrefabs) {
            CookOutput extraOut(allocator);
            if (!CookAsset(scene, cook.prefab, id, extraOut) ||
                !extraPackages.TryEmplaceBack(allocator) ||
                !extraSidecars.TryEmplaceBack(allocator) ||
                !extraPackages[extraPackages.Size() - 1].TryAppend(extraOut.sink.Bytes()) ||
                !extraSidecars[extraSidecars.Size() - 1].TryAppend(extraOut.sidecar.Bytes())) {
                return false;
            }
        }

        if (prefabFlattenVersion == PrefabCookFlattenVersion) {
            return prefab.TryAppend(prefabOut.sink.Bytes()) &&
                   prefabSidecar.TryAppend(prefabOut.sidecar.Bytes());
        }

        CookRig other(allocator, scene.env.types);
        other.prefab.SetTestLimits(prefabFlattenVersion, MaxPrefabCookClosure,
                                   PrefabCookHardDependencyBudget);
        CookOutput otherOut(allocator);
        return other.ready && CookAsset(scene, other.prefab, PrefabId, otherOut) &&
               prefab.TryAppend(otherOut.sink.Bytes()) &&
               prefabSidecar.TryAppend(otherOut.sidecar.Bytes());
    }

    // bindInInitialize가 false면 PrefabSubsystem을 붙이지 않은 채 둔다(BindManager는 시험이
    // 부른다).
    bool Start(bool bindInInitialize = true,
               uint32 prefabFlattenVersion = PrefabCookFlattenVersion) noexcept {
        if (!Cook(prefabFlattenVersion)) {
            return false;
        }

        LoaderNode& node = rig.scene.Add(LevelId);
        node.cookedPackage = level.View();
        node.cookedSidecar = sidecar.View();
        LoaderNode& prefabNode = rig.scene.Add(PrefabId);
        prefabNode.cookedPackage = prefab.View();
        prefabNode.cookedSidecar = prefabSidecar.View();
        for (usize index = 0; index < extraPrefabs.Size(); ++index) {
            LoaderNode& extraNode = rig.scene.Add(extraPrefabs[index]);
            extraNode.cookedPackage = extraPackages[index].View();
            extraNode.cookedSidecar = extraSidecars[index].View();
        }

        if (!rig.Cook()) {
            return false;
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        if (!rig.Start()) {
            return false;
        }

        bindTarget = bindInInitialize ? rig.manager.Get() : nullptr;
        bindResult = ErrorCode::NotFound;
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = PrefabSubsystem::Type();
        subsystems[2] = MakeSubsystemType<WorldSubsystem, BinderSubsystem>(
            "PrefabBinder", Span<const SubsystemKey>(BinderDependencies, 1));
        WorldDesc desc;
        desc.name = "PrefabGame";
        desc.kind = WorldKind::Game;
        desc.context = {0x50464757ull, 1};
        // Engine이 만드는 Game World처럼 이름 풀을 준다(배치 기록 추가 노드의 Name 값을 읽는다).
        desc.objects.names = &scene.names;
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 3);
        auto made = UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator,
                                              scene.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        prefabs = world->GetSubsystem<PrefabSubsystem>();
        return loader != nullptr && prefabs != nullptr && loader->BindManager(*rig.manager);
    }

    Result<LevelLoadTicket> Request(LoadRecord& record, Guid instance) noexcept {
        SoftObjectRef<LevelAsset> asset(scene.env.allocator);
        (void)asset.TryAssign(FixedId(LevelId), "");
        LevelLoadOptions options;
        options.levelInstanceGuid = instance;
        return loader->RequestLevel(asset, options, Record(scene.env.allocator, record));
    }

    // 에셋을 상주시키고(Pump) 로더 단계를 넘긴다(두 기록이 끝날 때까지).
    bool Run(const LoadRecord& first, const LoadRecord& second) noexcept {
        for (uint32 round = 0; round < MaxLoadRounds; ++round) {
            if (!rig.Settle()) {
                return false;
            }

            loader->Advance();
            if (first.calls != 0 && second.calls != 0) {
                return true;
            }
        }

        return false;
    }

    // 펼친 Actor가 정리되게 프레임을 넘기고 Pump한다.
    bool Frame() noexcept {
        return world->Tick(1.0 / 60.0).IsOk() && rig.Pump();
    }

    // done이 참이 될 때까지 Frame을 되풀이한다(횟수 상한 — 넘거나 Frame이 실패하면 false).
    template <typename Done>
    bool FrameUntil(Done done) noexcept {
        for (uint32 round = 0; round < MaxLoadRounds; ++round) {
            if (!Frame()) {
                return false;
            }

            if (done()) {
                return true;
            }
        }

        return false;
    }

    // instance로 로드한 Level의 배치 인스턴스 Actor다.
    ObjectHandle ExpandedOf(Guid levelInstance) noexcept {
        PrefabWorld& owner = *prefabs->Prefabs();
        const PrefabInstanceId id =
            owner.FindInstanceByGuid(PrefabInstanceKey(levelInstance, FirstInstance));
        const PrefabInstanceRecord* record = owner.FindInstance(id);
        return record != nullptr && record->actors.Size() == 1 ? record->actors[0] : ObjectHandle{};
    }

    // level의 영속 SaveActor 값이 가리키는 객체다(referrer Level 기준 해석).
    ObjectHandle TargetOf(ObjectHandle levelHandle) noexcept {
        ObjectHandle pointer{};
        (void)world->With<Level>(levelHandle, [&](Level& value) noexcept {
            for (const ObjectHandle actor : value.Actors()) {
                pointer = actor;
            }
        });
        Guid target{};
        if (pointer.IsNull() || !world->With<SaveActor>(pointer, [&](SaveActor& value) noexcept {
                target = value.target.entity;
            })) {
            return ObjectHandle{};
        }

        EntityRef ref(scene.env.allocator);
        ref.entity = target;
        return world->Resolve(ref, levelHandle);
    }

    PlacementScene& scene;
    Array<uint8> level;
    Array<uint8> sidecar;
    Array<uint8> prefab;
    Array<uint8> prefabSidecar;
    // PrefabId 밖에 함께 쿠킹·올리는 prefab이다(추가 중첩 배치의 기준 Holder·G — 늘 기본 판).
    Array<uint64> extraPrefabs;
    Array<Array<uint8>> extraPackages;
    Array<Array<uint8>> extraSidecars;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorldSubsystemType subsystems[3];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    PrefabSubsystem* prefabs = nullptr;
};

} // namespace

// 레벨 인스턴스 둘: 같은 쿠킹 레벨을 서로 다른 levelInstanceGuid로 로드하면 둘 다 배치를 펼치고
// (failedPlacements 0 — 레벨 쿠킹이 배치 기록 키를 쿠킹 prefab 키로 맞춰 대조를 지난다, Cooked
// 구성은 Editor 비교를 하지 않아 revisionChanged 0) 펼친
// Actor의 World 안 ID가 다르며, 본문 SaveActor의 SoftEntityId(지역 값)는 자기 인스턴스의 펼친
// Actor로 풀린다. 하나를 내려도 장부 lease가 prefab 단위를 남기고, 둘 다 내리면 다음 Pump가
// Discard한다. PrefabSubsystem은 Subsystem Initialize 안의 BindManager로 붙는다(HookScope 경로).
TEST(PrefabSubsystem_LoadsTwoLevelInstances) {
    PlacementScene scene("prefab-subsystem-instances");
    REQUIRE(scene.ready);
    Guid local;
    REQUIRE(SaveEditorLevel(scene, local));

    GameScene game(scene);
    REQUIRE(game.Start());
    CHECK(bindResult == ErrorCode::None);
    REQUIRE(game.prefabs->Prefabs() != nullptr && game.prefabs->Placements() != nullptr);
    CHECK(game.prefabs->Manager() == game.rig.manager.Get());
    CHECK(game.prefabs->BindManager(*game.rig.manager));
    {
        AssetManager other(game.rig.config);
        CHECK(game.prefabs->BindManager(other).Error() == ErrorCode::AlreadyExists);
    }

    LoadRecord north;
    LoadRecord south;
    // 티켓을 놓으면 요청이 취소되므로 끝날 때까지 쥔다.
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    REQUIRE(south.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
    const PrefabPlacementStats& stats = game.prefabs->Placements()->Stats();
    CHECK(stats.spawned == 2 && stats.failed == 0 && stats.revisionChanged == 0);

    const ObjectHandle northActor = game.ExpandedOf(NorthInstance);
    const ObjectHandle southActor = game.ExpandedOf(SouthInstance);
    REQUIRE(!northActor.IsNull() && !southActor.IsNull());
    CHECK(northActor != southActor);
    // 저장 값(entityGuid)은 둘 다 지역 값이고 World 안 ID는 레벨 인스턴스마다 다르다.
    CHECK(EntityOf(*game.world, northActor) == local);
    CHECK(EntityOf(*game.world, southActor) == local);
    const Guid northId = game.world->GetEntityId(northActor);
    const Guid southId = game.world->GetEntityId(southActor);
    CHECK(northId != southId && northId != local && southId != local);
    CHECK(game.world->FindActorByEntityId(northId) == northActor);
    CHECK(game.world->FindActorByEntityId(southId) == southActor);
    CHECK(game.TargetOf(north.level.Level()) == northActor);
    CHECK(game.TargetOf(south.level.Level()) == southActor);
    CHECK(game.prefabs->Prefabs()->HoldsLease(FixedId(PrefabId)));

    // 하나를 내려도 다른 인스턴스의 장부 lease가 prefab 단위를 붙잡는다.
    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.FrameUntil([&]() noexcept { return game.ExpandedOf(NorthInstance).IsNull(); }));
    REQUIRE(game.Frame());
    CHECK(game.rig.UnitOf(PrefabId).found);
    CHECK(!game.ExpandedOf(SouthInstance).IsNull());

    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
    REQUIRE(game.FrameUntil([&]() noexcept { return !game.rig.UnitOf(PrefabId).found; }));
    CHECK(!game.prefabs->Prefabs()->HoldsLease(FixedId(PrefabId)));
}

// 펼친 노드 참조 행의 게임 로드(14.8절 PF5f2): 편집기 저장·쿠킹한 레벨을 레벨 인스턴스 둘로
// 로드하면 둘 다 배치 실패·고아 0이고, 영속 Actor는 probe Actor 하나(EditorOnly Actor 빠짐)이며,
// single·link.target은 자기 인스턴스의 펼친 Actor·part를 가리킨다. EditorOnly 추가 노드를 가리키던
// list[0]은 null이다 — 그 행(editorOnly)과 EditorOnly 필드·EditorOnly referrer의 행은 쿠킹 본문에
// 없다(있었다면 Cooked spawn이 걷어 낸 대상이라 고아 Error).
TEST(PrefabSubsystem_RestoresExpandedReferencesPerInstance) {
    PlacementScene scene("prefab-subsystem-references");
    REQUIRE(scene.ready);
    REQUIRE(SaveReferencingLevel(scene));

    GameScene game(scene);
    REQUIRE(game.Start());
    LoadRecord north;
    LoadRecord south;
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    REQUIRE(south.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
    CHECK(north.level.OrphanedReferences() == 0 && south.level.OrphanedReferences() == 0);
    CHECK(game.loader->Stats().orphanedReferences == 0);

    auto expect = [&](const LoadRecord& record, Guid instance) noexcept {
        const ObjectHandle levelHandle = record.level.Level();
        const ObjectHandle expanded = game.ExpandedOf(instance);
        REQUIRE(!expanded.IsNull());
        auto persistent = game.world->With<Level>(
            levelHandle, [](Level& value) noexcept { return value.Actors().Size(); });
        REQUIRE(persistent);
        CHECK(persistent.Value() == 1);
        const ObjectHandle probe = FindProbe(*game.world, levelHandle);
        REQUIRE(!probe.IsNull());
        const ProbeView view = ReadProbe(*game.world, probe);
        CHECK(view.single == expanded);
        CHECK(view.link == PartOf(*game.world, expanded) && !view.link.IsNull());
        CHECK(view.listSize == 1 && view.first.IsNull());
    };
    expect(north, NorthInstance);
    expect(south, SouthInstance);
    CHECK(game.ExpandedOf(NorthInstance) != game.ExpandedOf(SouthInstance));

    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
    REQUIRE(game.FrameUntil([&]() noexcept { return !game.rig.UnitOf(PrefabId).found; }));
}

// 붙기 실패 되돌리기: World 장부를 이미 다른 쪽이 묶었거나(PrefabWorld::Create) PrefabPlacement
// 배치 hook이 이미 묶였으면(PrefabLevelPlacements::Create) BindManager는 AlreadyExists이고 만든
// 것을 거꾸로 없앤다 — prefab 상태가 없고 manager가 비며 장부·캐시 Discard 통지가 풀려 다음
// BindManager가 붙는다.
TEST(PrefabSubsystem_BindRollsBack) {
    PlacementScene scene("prefab-subsystem-rollback");
    REQUIRE(scene.ready);
    Guid local;
    REQUIRE(SaveEditorLevel(scene, local));

    GameScene game(scene);
    REQUIRE(game.Start(false));
    World& world = *game.world;
    PrefabSubsystem& prefabs = *game.prefabs;
    AssetManager& manager = *game.rig.manager;
    REQUIRE(prefabs.Prefabs() == nullptr && prefabs.Manager() == nullptr);

    // World 장부가 이미 묶임: PrefabWorld::Create 실패, 캐시 통지를 푼다.
    REQUIRE(world.BindActorLedger(&NoRelease, nullptr));
    CHECK(prefabs.BindManager(manager).Error() == ErrorCode::AlreadyExists);
    CHECK(prefabs.Prefabs() == nullptr && prefabs.Placements() == nullptr);
    CHECK(prefabs.Manager() == nullptr);
    world.UnbindActorLedger();

    // 배치 hook이 이미 묶임: PrefabLevelPlacements::Create 실패, PrefabWorld도 없애 장부가 빈다.
    LevelPlacementHooks hooks;
    hooks.spawn = &NoSpawn;
    REQUIRE(world.BindLevelPlacementHooks(GeneratedType<PrefabPlacement>::Id(), hooks));
    CHECK(prefabs.BindManager(manager).Error() == ErrorCode::AlreadyExists);
    CHECK(prefabs.Prefabs() == nullptr && prefabs.Placements() == nullptr);
    CHECK(prefabs.Manager() == nullptr);
    CHECK(world.BindActorLedger(&NoRelease, nullptr));
    world.UnbindActorLedger();
    REQUIRE(world.UnbindLevelPlacementHooks(GeneratedType<PrefabPlacement>::Id()));

    // 두 번 되돌린 뒤에도 캐시 통지가 비어 있어 붙는다.
    REQUIRE(prefabs.BindManager(manager));
    CHECK(prefabs.Prefabs() != nullptr && prefabs.Placements() != nullptr);
    CHECK(prefabs.Manager() == &manager);
}

// 생성 판정: Editor·Tryout World에는 PrefabSubsystem이 생기지 않는다(편집기가
// PrefabEditorArchetypes로 묶고 Tryout은 PF5g다). Game World라도 manager를 받기 전에는 prefab
// 상태가 없다.
TEST(PrefabSubsystem_GameWorldOnly) {
    PlacementScene scene("prefab-subsystem-kinds");
    REQUIRE(scene.ready);
    const WorldSubsystemType types[] = {PrefabSubsystem::Type()};
    for (const WorldKind kind : {WorldKind::Editor, WorldKind::Tryout, WorldKind::Game}) {
        WorldDesc desc;
        desc.name = "PrefabKinds";
        desc.kind = kind;
        desc.context = {0x50464b44ull, static_cast<uint64>(kind)};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = types;
        auto made = UniquePtr<World>::TryMake(scene.env.allocator, scene.env.allocator,
                                              scene.env.types, desc);
        REQUIRE(made);
        REQUIRE(made.Value()->Initialize());
        PrefabSubsystem* prefabs = made.Value()->GetSubsystem<PrefabSubsystem>();
        if (kind != WorldKind::Game) {
            CHECK(prefabs == nullptr);
        } else {
            REQUIRE(prefabs != nullptr);
            CHECK(prefabs->Prefabs() == nullptr && prefabs->Placements() == nullptr);
            CHECK(prefabs->Manager() == nullptr);
        }

        REQUIRE(made.Value()->Shutdown());
    }
}

// 쿠킹 키 대조(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B4): 레벨을 쿠킹한 뒤 prefab만 다른
// 평탄화 판으로 쿠킹하면 게임 로드가 그 배치를 펼치지 않는다 — 인스턴스마다 실패 배치 1이고 진단은
// Unsupported·PrefabCookedRevisionMismatch다. 같은 판이면 펼친다(LoadsTwoLevelInstances).
TEST(PrefabSubsystem_CookedRevisionMismatchSkipsPlacement) {
    PlacementScene scene("prefab-subsystem-mismatch");
    REQUIRE(scene.ready);
    Guid local;
    REQUIRE(SaveEditorLevel(scene, local));

    layered_test::LogCount mismatch("Unsupported, PrefabCookedRevisionMismatch");
    REQUIRE(mismatch.started);
    GameScene game(scene);
    REQUIRE(game.Start(true, PrefabCookFlattenVersion + 1));
    LoadRecord north;
    LoadRecord south;
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    REQUIRE(south.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 1 && south.level.FailedPlacements() == 1);
    const PrefabPlacementStats& stats = game.prefabs->Placements()->Stats();
    CHECK(stats.spawned == 0 && stats.failed == 2);
    CHECK(game.ExpandedOf(NorthInstance).IsNull() && game.ExpandedOf(SouthInstance).IsNull());
    CHECK(mismatch.Count() == 2);

    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
}

// 쿠킹 prefab에서 빠진 노드의 항목(16.37.3절 B3 8): EditorOnly 노드의 값 항목, 그 아래 EditorOnly
// 타입 추가 노드, 그 노드를 weak로 가리키는 남는 추가 노드가 있는 배치를 쿠킹해 로드하면 배치가
// 진단 없이 펼쳐지고(실패·사라진 노드 참조 경고 없음) 남는 추가 노드가 펼친 Actor에 있다.
// EditorOnly 타입 추가 노드는 없고 weak 값은 null이다.
TEST(PrefabSubsystem_EditorOnlyNodeOverridesSpawn) {
    PlacementScene scene("prefab-subsystem-editor-only");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene, false, true));
    REQUIRE(SaveDroppedOverridesLevel(scene));

    layered_test::LogCount removed("PrefabReferenceToRemovedNode");
    REQUIRE(removed.started);
    GameScene game(scene);
    REQUIRE(game.Start());
    LoadRecord north;
    LoadRecord south;
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
    CHECK(removed.Count() == 0);
    const ObjectHandle actor = game.ExpandedOf(NorthInstance);
    REQUIRE(!actor.IsNull());
    CHECK(FindComponent<SaveComponent>(*game.world, actor) != ObjectHandle{});
    CHECK(FindComponent<EditorMarkerScene>(*game.world, actor).IsNull());
    const ObjectHandle probe = FindComponent<ReferenceProbeComponent>(*game.world, actor);
    REQUIRE(!probe.IsNull());
    auto weak = game.world->With<ReferenceProbeComponent>(
        probe, [](ReferenceProbeComponent& value) noexcept { return value.weak.Handle(); });
    REQUIRE(weak);
    CHECK(weak.Value().IsNull());

    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
}

// 경고성 적용 진단(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B3 7): 배치 probe가 prefab에서
// 지운 노드를 weak로 가리켜도 레벨 쿠킹은 성공하고 게임 로드가 그 배치를 펼친다(실패 배치 0).
// probe는 펼친 Actor에 있고 weak 값은 null이다.
TEST(PrefabSubsystem_WarningIssuePlacementSpawns) {
    PlacementScene scene("prefab-subsystem-warning-issue");
    REQUIRE(scene.ready);
    REQUIRE(SaveRemovedReferenceLevel(scene));

    GameScene game(scene);
    REQUIRE(game.Start());
    LoadRecord north;
    LoadRecord south;
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
    const ObjectHandle actor = game.ExpandedOf(NorthInstance);
    REQUIRE(!actor.IsNull());
    const ObjectHandle probe = FindComponent<ReferenceProbeComponent>(*game.world, actor);
    REQUIRE(!probe.IsNull());
    auto weak = game.world->With<ReferenceProbeComponent>(
        probe, [](ReferenceProbeComponent& value) noexcept { return value.weak.Handle(); });
    REQUIRE(weak);
    CHECK(weak.Value().IsNull());

    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
}

// 추가 중첩 배치의 게임 로드(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 3·4·6): Holder 배치에
// G = Lamp를 레벨 인스턴스 편집으로 더하고 G 층 part에 값을 둔 레벨을 쿠킹해 로드하면 층 인스턴스로
// 펼친다 — 실패 배치 0, 층 Actor 지역 Entity가 편집기 spawn과 같은 Derive(I, Derive(G, X)), part
// 값이 적용되고 EditorOnly 층 노드는 없다. 층 원형이 기준·G lease를 쥐고(HeldLeaseCount = 2) 레벨을
// 내리면 인스턴스와 함께 반납된다(G 단위 Discard). G만 다른 평탄화 판으로 다시 쿠킹하면 그 배치는
// 펼치지 않는다(PrefabCookedRevisionMismatch, asset = G). 모든 노드가 EditorOnly인 G면 배치가 실패
// 없이 펼쳐지고 층에는 아무것도 없다.
TEST(PrefabSubsystem_NestedInstancePlacementSpawns) {
    {
        PlacementScene scene("prefab-subsystem-nested");
        REQUIRE(scene.ready);
        REQUIRE(AuthorMarkedPrefab(scene));
        Guid holderNode{};
        REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
        const Guid lampNode = EntityOf(*scene.author, scene.authored);
        REQUIRE(SaveNestedPlacementLevel(scene, PrefabId, lampNode, true, false));

        GameScene game(scene);
        REQUIRE(game.extraPrefabs.TryPushBack(HolderId));
        REQUIRE(game.Start());
        LoadRecord north;
        LoadRecord south;
        auto northTicket = game.Request(north, NorthInstance);
        auto southTicket = game.Request(south, SouthInstance);
        REQUIRE(northTicket && southTicket);
        REQUIRE(game.Run(north, south));
        REQUIRE(north.error == ErrorCode::None);
        REQUIRE(south.error == ErrorCode::None);
        CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
        PrefabWorld& owner = *game.prefabs->Prefabs();
        const PrefabInstanceId id =
            owner.FindInstanceByGuid(PrefabInstanceKey(NorthInstance, FirstInstance));
        const PrefabInstanceRecord* record = owner.FindInstance(id);
        REQUIRE(record != nullptr);
        CHECK(record->archetype->HeldLeaseCount() == 2);
        CHECK(record->archetype->Configuration() == ClassDefaultsConfiguration::Cooked);
        const Guid layer[] = {NestedLayerNode};
        auto layerActor = FindPrefabNode(owner, id, layer, lampNode);
        REQUIRE(layerActor);
        CHECK(EntityOf(*game.world, layerActor.Value()) ==
              DerivePrefabEntityId(FirstInstance, DerivePrefabEntityId(NestedLayerNode, lampNode)));
        CHECK(PartSetting(*game.world, layerActor.Value()) == ChangedSetting);
        CHECK(FindComponent<EditorValueScene>(*game.world, layerActor.Value()).IsNull());
        auto holderActor = FindPrefabNode(owner, id, holderNode);
        CHECK(holderActor);

        REQUIRE(game.loader->UnloadLevel(Move(north.level)));
        REQUIRE(game.loader->UnloadLevel(Move(south.level)));
        REQUIRE(game.FrameUntil([&]() noexcept { return !game.rig.UnitOf(PrefabId).found; }));
        CHECK(!game.rig.UnitOf(HolderId).found);
    }

    {
        // G만 다른 평탄화 판으로 다시 쿠킹한다(PrefabId = G).
        PlacementScene scene("prefab-subsystem-nested-mismatch");
        REQUIRE(scene.ready);
        REQUIRE(AuthorMarkedPrefab(scene));
        Guid holderNode{};
        REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
        REQUIRE(SaveNestedPlacementLevel(scene, PrefabId, EntityOf(*scene.author, scene.authored),
                                         false, false));
        layered_test::LogCount mismatch("against another revision of its added nested prefab");
        REQUIRE(mismatch.started);
        GameScene game(scene);
        REQUIRE(game.extraPrefabs.TryPushBack(HolderId));
        REQUIRE(game.Start(true, PrefabCookFlattenVersion + 1));
        LoadRecord north;
        LoadRecord south;
        auto northTicket = game.Request(north, NorthInstance);
        auto southTicket = game.Request(south, SouthInstance);
        REQUIRE(northTicket && southTicket);
        REQUIRE(game.Run(north, south));
        REQUIRE(north.error == ErrorCode::None);
        CHECK(north.level.FailedPlacements() == 1 && south.level.FailedPlacements() == 1);
        CHECK(mismatch.Count() == 2);
        REQUIRE(game.loader->UnloadLevel(Move(north.level)));
        REQUIRE(game.loader->UnloadLevel(Move(south.level)));
    }

    // 모든 노드가 EditorOnly인 G(노드 0개 층).
    PlacementScene scene("prefab-subsystem-nested-editor-only");
    REQUIRE(scene.ready);
    Guid holderNode{};
    Guid markerNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
    REQUIRE(AuthorSingleActorPrefab<EditorMarkerActor>(scene, EditorOnlyPrefabId,
                                                       EditorOnlyPrefabPath, markerNode));
    REQUIRE(SaveNestedPlacementLevel(scene, EditorOnlyPrefabId, markerNode, false, true));
    GameScene game(scene);
    REQUIRE(game.extraPrefabs.TryPushBack(HolderId));
    REQUIRE(game.extraPrefabs.TryPushBack(EditorOnlyPrefabId));
    REQUIRE(game.Start());
    LoadRecord north;
    LoadRecord south;
    auto northTicket = game.Request(north, NorthInstance);
    auto southTicket = game.Request(south, SouthInstance);
    REQUIRE(northTicket && southTicket);
    REQUIRE(game.Run(north, south));
    REQUIRE(north.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0 && south.level.FailedPlacements() == 0);
    PrefabWorld& owner = *game.prefabs->Prefabs();
    const PrefabInstanceId id =
        owner.FindInstanceByGuid(PrefabInstanceKey(NorthInstance, FirstInstance));
    const PrefabInstanceRecord* record = owner.FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->actors.Size() == 1);
    // 노드 0개 층도 G lease를 쥔다(층 표에 들고 Stage만 건너뛴다).
    CHECK(record->archetype->HeldLeaseCount() == 2);
    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
    REQUIRE(game.loader->UnloadLevel(Move(south.level)));
}

} // namespace rocks::prefab_subsystem_tests_file
