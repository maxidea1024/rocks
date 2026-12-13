#include "../../../Runtime/AssetRuntime/Tests/GateStreamedIoTestSupport.h"
#include "../../../Runtime/AssetRuntime/Tests/ManagerTestSupport.h"
#include "PrefabLayeredTestScene.h"
#include "PrefabPlacementTestScene.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssetsEditor/LevelCook.h>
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
// 펼친 Actor 수명에 묶는다. 프리팹 쿠킹은 PF8 전까지 Unsupported라 시험이 PrefabAsset 쿠킹 패키지를
// Cooked 표로 직접 쓴다. 펼친 노드를 가리키던 weak 값은 인스턴스마다 자기 펼친 객체로 되살아난다
// (14.8절 PF5f2).

namespace rocks::prefab_subsystem_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr uint64 CookedPrefabContextHigh = 0x50465343ull;
constexpr uint32 BodyBulkId = 1;
// 손으로 쓴 쿠킹 패키지의 쿠킹 키 표지다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1 — 구성
// 칸과 EditorOnly 노드가 없는 평범한 prefab은 평탄화해도 같은 본문이라 쿠킹 칸은 키만 둔다).
constexpr uint8 CookedRevisionMark = 0x43;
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

// 저장한 레벨 패키지를 레벨 쿠킹 처리기로 쿠킹한다(패키지·sidecar byte).
bool CookLevelPackage(PlacementScene& scene, Array<uint8>& package,
                      Array<uint8>& sidecar) noexcept {
    AssetEnv& env = scene.env;
    EditorPackageSet& set = *scene.set;
    auto opened = set.Open(FixedId(LevelId));
    auto entry = scene.project.index.FindById(FixedId(LevelId));
    const EditorPackageInfo* info = set.Find(FixedId(LevelId));
    if (!opened || !entry || info == nullptr) {
        return false;
    }

    const PackageWriteOptions expected = CookedOptions();
    TargetProfile profile(env.allocator);
    if (!profile.id.TryAssign(expected.profileId)) {
        return false;
    }

    LevelCookProcessor processor(env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    MemoryPackageSink sink(env.allocator);
    MemoryPackageSink side(env.allocator);
    AssetDiagnostic failure;
    CookContext context;
    context.allocator = &env.allocator;
    context.registry = &set.Registry();
    context.access = set.Access();
    context.package = opened.Value();
    context.entry = entry.Value();
    context.index = &scene.project.index;
    context.hooks = &scene.hooks;
    context.profile = &profile;
    context.profileSettings = expected.profileSettings;
    context.cookerVersion = expected.cookerVersion;
    context.bulkSource = info->store;
    context.sink = &sink;
    context.sidecar = &side;
    context.failure = &failure;
    context.dependencies = &opener;
    if (!RegisterLevelCookProcessor(&processor, table) || !processor.Cook(context)) {
        return false;
    }

    return package.TryAppend(sink.Bytes()) && sidecar.TryAppend(side.Bytes());
}

// 편집기 PrefabAsset(본문·노드 정보)으로 PrefabAsset 쿠킹 패키지를 쓴다. 타입 표는 Cooked 구성으로
// 다시 센다(쿠킹 본문의 표와 같다 — 프리팹 쿠킹은 PF8).
bool WriteCookedPrefab(PlacementScene& scene, Array<uint8>& out) noexcept {
    AssetEnv& env = scene.env;
    EditorPackageSet& set = *scene.set;
    auto opened = set.Open(FixedId(PrefabId));
    const EditorPackageInfo* info = set.Find(FixedId(PrefabId));
    if (!opened || info == nullptr || info->store == nullptr) {
        return false;
    }

    auto representative = set.Registry().FindChild(set.Access(), opened.Value(), StringView());
    const PrefabAsset* source =
        representative ? Pointer<PrefabAsset>(set.Registry(), representative.Value()) : nullptr;
    if (source == nullptr) {
        return false;
    }

    auto body = info->store->ReadBulk(source->body);
    if (!body) {
        return false;
    }

    Array<uint8> bytes(env.allocator);
    WorldBodyDescription description(env.allocator);
    World& author = *scene.author;
    if (!bytes.TryAppend(body.Value()) ||
        !DescribeWorldBody(env.allocator, author.Objects(), env.types, author.Access(),
                           bytes.View(), ClassDefaultsConfiguration::Cooked,
                           MakePrefabGraphLimits(), description)) {
        return false;
    }

    RegistryOptions options;
    options.names = &env.names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    auto registry =
        UniquePtr<ObjectRegistry>::TryMake(env.allocator, env.allocator, env.types,
                                           ContextId{CookedPrefabContextHigh, PrefabId}, options);
    if (!registry) {
        return false;
    }

    ObjectRegistry& objects = *registry.Value();
    auto made = NewPackage(objects, objects.OwnerAccess(), FixedId(PrefabId), PackageKind::Cooked);
    if (!made) {
        return false;
    }

    const ObjectHandle asset =
        Make<PrefabAsset>(objects, GeneratedType<PrefabAsset>::Id(), made.Value().Handle(), "");
    PrefabAsset* prefab = Pointer<PrefabAsset>(objects, asset);
    if (prefab == nullptr) {
        return false;
    }

    TestBulkSource bulk;
    prefab->body = bulk.Add(BodyBulkId, bytes.View(), PackageBulkPlacement::Package);
    prefab->objectCount = description.objectCount;
    prefab->contentRevision = source->contentRevision;
    prefab->cookedRevision.bytes[0] = CookedRevisionMark;
    if (!prefab->nodeInfo.TryAppend(source->nodeInfo.View()) ||
        !prefab->bodyTypes.TryAppend(description.types.View()) ||
        !prefab->bodySubobjects.TryAppend(description.subobjects.View())) {
        return false;
    }

    PackageWriteOptions write = CookedOptions();
    write.bulkSource = &bulk;
    Array<uint8> written = Write(env.allocator, objects, made.Value().Handle(), write);
    return !written.IsEmpty() && out.TryAppend(written.View());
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
          prefab(owner.env.allocator), rig(owner.env), io(owner.env.allocator) {
    }

    ~GameScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        bindTarget = nullptr;
    }

    // bindInInitialize가 false면 PrefabSubsystem을 붙이지 않은 채 둔다(BindManager는 시험이
    // 부른다).
    bool Start(bool bindInInitialize = true) noexcept {
        if (!CookLevelPackage(scene, level, sidecar) || !WriteCookedPrefab(scene, prefab)) {
            return false;
        }

        LoaderNode& node = rig.scene.Add(LevelId);
        node.cookedPackage = level.View();
        node.cookedSidecar = sidecar.View();
        rig.scene.Add(PrefabId).cookedPackage = prefab.View();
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
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorldSubsystemType subsystems[3];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    PrefabSubsystem* prefabs = nullptr;
};

} // namespace

// 레벨 인스턴스 둘: 같은 쿠킹 레벨을 서로 다른 levelInstanceGuid로 로드하면 둘 다 배치를 펼치고
// (failedPlacements 0, Cooked 구성은 Editor baseRevision과 비교하지 않아 revisionChanged 0) 펼친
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

// 레벨 쿠킹(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절 N6): 배치 override
// payload 안 Soft 값은 PF8 전까지 쿠킹 의존 표에 들지 않으므로 그 수를 Warning으로 남긴다. 배치
// override에 Soft 값이 없는 레벨은 경고가 없다.
TEST(PrefabSubsystem_LevelCookWarnsPlacementSoftValues) {
    constexpr const char* needle = "soft references inside override payloads";
    {
        PlacementScene scene("prefab-subsystem-cook-plain");
        REQUIRE(scene.ready);
        Guid local;
        REQUIRE(SaveEditorLevel(scene, local));
        layered_test::LogCount warnings(needle);
        REQUIRE(warnings.started);
        Array<uint8> package(scene.env.allocator);
        Array<uint8> sidecar(scene.env.allocator);
        REQUIRE(CookLevelPackage(scene, package, sidecar));
        CHECK(warnings.Count() == 0);
    }

    PlacementScene scene("prefab-subsystem-cook-soft");
    REQUIRE(scene.ready);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Open());
        PrefabPlacement placement(scene.env.allocator);
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(MakeSoftOrphanSet(FixedId(BaseId), placement.overrides));
        REQUIRE(SpawnPrefabPlacement(*side.placements, side.level, placement));
        REQUIRE(side.Save());
    }

    layered_test::LogCount warnings(needle);
    REQUIRE(warnings.started);
    Array<uint8> package(scene.env.allocator);
    Array<uint8> sidecar(scene.env.allocator);
    REQUIRE(CookLevelPackage(scene, package, sidecar));
    CHECK(warnings.Count() == 1);
}

} // namespace rocks::prefab_subsystem_tests_file
