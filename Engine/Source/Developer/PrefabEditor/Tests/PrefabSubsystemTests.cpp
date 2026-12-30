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
#include <WorldTestFixtures/InspectorPlatformFixture.generated.h>
#include <WorldTestFixtures/InspectorPlatformFixture.h>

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

using PlatformProbe = world_fixture::InspectorPlatformProbeComponent;

// 플랫폼별 값 시험이 쓰는 이름이다. 시험 쿠킹의 대상 프로파일은 Windows다.
struct PlatformNames {
    explicit PlatformNames(NamePool& names) noexcept
        : windows(names.TryIntern("Windows").Value()), android(names.TryIntern("Android").Value()) {
    }

    Name windows;
    Name android;
};

constexpr int32 PlatformTableKey = 7;

bool SetPlatformScale(PerPlatformFloat& value, float fallback, Name platform,
                      float overridden) noexcept {
    value.defaultValue = fallback;
    return value.perPlatform.InsertOrAssign(platform, overridden).IsOk();
}

// 원형에 둘 값이다.
bool FillPrefabPlatforms(PlatformProbe& probe, const PlatformNames& names,
                         Allocator& allocator) noexcept {
    PerPlatformFloat row(allocator);
    PerPlatformFloat size(allocator);
    if (!SetPlatformScale(probe.scale, 1.0f, names.windows, 0.5f) ||
        !probe.scale.perPlatform.Insert(names.android, 0.25f) ||
        !probe.minLod.perPlatform.Insert(names.windows, 3) ||
        !probe.visible.perPlatform.Insert(names.windows, true) ||
        !probe.gated.perPlatform.Insert(names.windows, 6) ||
        !probe.entries.TryEmplaceBack(allocator) || !probe.entries.TryEmplaceBack(allocator) ||
        !SetPlatformScale(probe.entries[0].screenSize, 2.0f, names.windows, 4.0f) ||
        !SetPlatformScale(row, 1.0f, names.windows, 9.0f) ||
        !probe.table.Insert(PlatformTableKey, Move(row)) ||
        !SetPlatformScale(size, 1.0f, names.android, 5.0f) ||
        !probe.sizes.TryPushBack(Move(size))) {
        return false;
    }

    probe.minLod.defaultValue = 1;
    probe.gated.defaultValue = 5;
    probe.entries[1].screenSize.defaultValue = 3.0f;
    return true;
}

// 배치에서 바꿀 값이다: 기본값만(scale), 덮어쓴 값만(minLod), 덮어쓴 값 지움(visible), 통째로 적는
// 배열과 Map(entries, table), 원형에 없던 Optional(maybe), 둘 다(gated). sizes는 그대로 둔다.
bool ChangePlatforms(PlatformProbe& probe, const PlatformNames& names,
                     Allocator& allocator) noexcept {
    probe.scale.defaultValue = 10.0f;
    probe.gated.defaultValue = 50;
    PerPlatformFloat* const row = probe.table.Find(PlatformTableKey);
    return row != nullptr && probe.minLod.perPlatform.InsertOrAssign(names.windows, 8) &&
           probe.gated.perPlatform.InsertOrAssign(names.windows, 60) &&
           probe.visible.perPlatform.Erase(names.windows) &&
           SetPlatformScale(probe.entries[0].screenSize, 20.0f, names.windows, 40.0f) &&
           SetPlatformScale(*row, 1.0f, names.windows, 90.0f) &&
           SetPlatformScale(probe.maybe.Emplace(allocator), 1.0f, names.windows, 2.0f);
}

// 게임이 읽은 값이다(없는 자리는 -1).
struct PlatformValues {
    float scale = -1.0f;
    int32 minLod = -1;
    bool visible = false;
    int32 gated = -1;
    float entries[2] = {-1.0f, -1.0f};
    float table = -1.0f;
    float sizes = -1.0f;
    float maybe = -1.0f;
};

PlatformValues ReadPlatforms(World& world, ObjectHandle probe) noexcept {
    PlatformValues out;
    (void)world.With<PlatformProbe>(probe, [&](PlatformProbe& value) noexcept {
        out.scale = value.scale.defaultValue;
        out.minLod = value.minLod.defaultValue;
        out.visible = value.visible.defaultValue;
        out.gated = value.gated.defaultValue;
        for (usize index = 0; index < 2 && index < value.entries.Size(); ++index) {
            out.entries[index] = value.entries[index].screenSize.defaultValue;
        }

        const PerPlatformFloat* const row = value.table.Find(PlatformTableKey);
        out.table = row != nullptr ? row->defaultValue : -1.0f;
        out.sizes = value.sizes.Size() == 1 ? value.sizes[0].defaultValue : -1.0f;
        out.maybe = value.maybe.HasValue() ? value.maybe.Value().defaultValue : -1.0f;
    });
    return out;
}

// ChangePlatforms로 바꾼 값의 Windows 값인가. scale은 기본값만 바꿨으므로 원형의 Windows 값이
// 이긴다.
bool IsChanged(const PlatformValues& values) noexcept {
    return values.scale == 0.5f && values.minLod == 8 && !values.visible && values.gated == 60 &&
           values.entries[0] == 40.0f && values.entries[1] == 3.0f && values.table == 90.0f &&
           values.sizes == 1.0f && values.maybe == 2.0f;
}

// 저작 원형에 probe를 더해 다시 저장한다.
bool AuthorPlatformPrefab(PlacementScene& scene, const PlatformNames& names) noexcept {
    World& world = *scene.author;
    auto probe = world.AddComponent<PlatformProbe>(scene.authored);
    if (!probe) {
        return false;
    }

    auto filled = world.With<PlatformProbe>(probe.Value(), [&](PlatformProbe& value) noexcept {
        return FillPrefabPlatforms(value, names, world.Objects().ObjectAllocator());
    });
    AuthoredGuids guids;
    guids.value = probe.Value();
    const ObjectHandle roots[] = {scene.authored};
    return filled && filled.Value() &&
           SavePrefab(scene.env.allocator, *scene.set, scene.lock, world,
                      MakePrefabBodySaveInput(roots, guids.Guids()), FixedId(PrefabId))
               .IsOk();
}

// 배치 둘과 보통 Actor 하나를 둔 레벨을 저장한다. 첫 배치는 원형의 probe를 바꾸고 probe 하나를 더
// 갖는다(scale 기본 1, Windows 0.75). 둘째 배치는 그대로다. 보통 Actor의 probe는 scale 기본 1,
// Windows 0.3이다.
bool SavePlatformLevel(PlacementScene& scene, const PlatformNames& names) noexcept {
    EditorSide side(scene);
    if (!side.Start(2) || !side.Open()) {
        return false;
    }

    auto changed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    auto plain = side.Place(SecondInstance, At(0.0, SecondY, 0.0));
    if (!changed || !plain) {
        return false;
    }

    World& world = *side.world;
    Allocator& allocator = world.Objects().ObjectAllocator();
    const ObjectHandle actor = side.ActorOf(changed.Value());
    const ObjectHandle placedProbe = FindComponent<PlatformProbe>(world, actor);
    SpawnParams params;
    params.level = side.level;
    auto holder = world.SpawnActor<SaveActor>(params);
    if (placedProbe.IsNull() || !holder) {
        return false;
    }

    auto rewritten = world.With<PlatformProbe>(placedProbe, [&](PlatformProbe& value) noexcept {
        return ChangePlatforms(value, names, allocator);
    });
    auto added = world.AddComponent<PlatformProbe>(actor);
    auto own = world.AddComponent<PlatformProbe>(holder.Value());
    if (!rewritten || !rewritten.Value() || !added || !own) {
        return false;
    }

    auto addedSet = world.With<PlatformProbe>(added.Value(), [&](PlatformProbe& value) noexcept {
        return SetPlatformScale(value.scale, 1.0f, names.windows, 0.75f);
    });
    auto ownSet = world.With<PlatformProbe>(own.Value(), [&](PlatformProbe& value) noexcept {
        return SetPlatformScale(value.scale, 1.0f, names.windows, 0.3f);
    });
    return addedSet && addedSet.Value() && ownSet && ownSet.Value() && side.Save().IsOk();
}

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
        CHECK(persistent.Value() == 2);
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

// 쿠킹이 푸는 플랫폼별 값(Docs/Design/VirtualTexture 5.4절): 레벨 본문의 component, 프리팹의 쿠킹
// 원형, 레벨에 놓은 프리팹의 덮어쓰기(기본값만·덮어쓴 값만·지움·통째로 적는 배열과 Map·새 Optional·
// 추가 노드)가 모두 게임에서 Windows의 값이다. 게임은 기본값 자리만 읽는다.
TEST(PrefabSubsystem_PlatformValuesCookToTarget) {
    PlacementScene scene("prefab-subsystem-platform-values");
    REQUIRE(scene.ready);
    const PlatformNames names(scene.names);
    REQUIRE(AuthorPlatformPrefab(scene, names));
    REQUIRE(SavePlatformLevel(scene, names));

    GameScene game(scene);
    REQUIRE(game.Start());
    LoadRecord north;
    auto ticket = game.Request(north, NorthInstance);
    REQUIRE(ticket);
    REQUIRE(game.Run(north, north));
    REQUIRE(north.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0);
    World& world = *game.world;

    // 바뀐 배치다.
    const ObjectHandle changed = game.ExpandedOf(NorthInstance);
    REQUIRE(!changed.IsNull());
    Array<ObjectHandle> probes(scene.env.allocator);
    REQUIRE(world.With<Actor>(changed, [&](Actor& value) noexcept {
        for (const ObjectHandle component : value.Components()) {
            (void)probes.TryPushBack(component);
        }
    }));
    ObjectHandle original{};
    ObjectHandle added{};
    for (const ObjectHandle component : probes) {
        if (!world.With<PlatformProbe>(component, [](PlatformProbe&) noexcept {})) {
            continue;
        }

        // 더한 probe에는 배열 원소가 없다.
        const bool isOriginal = ReadPlatforms(world, component).entries[0] >= 0.0f;
        (isOriginal ? original : added) = component;
    }

    REQUIRE(!original.IsNull() && !added.IsNull());
    const PlatformValues placed = ReadPlatforms(world, original);
    CHECK(IsChanged(placed));
    CHECK(ReadPlatforms(world, added).scale == 0.75f);

    // 그대로 둔 배치는 원형의 값이다.
    PrefabWorld& owner = *game.prefabs->Prefabs();
    const PrefabInstanceRecord* const record = owner.FindInstance(
        owner.FindInstanceByGuid(PrefabInstanceKey(NorthInstance, SecondInstance)));
    REQUIRE(record != nullptr && record->actors.Size() == 1);
    const PlatformValues plain =
        ReadPlatforms(world, FindComponent<PlatformProbe>(world, record->actors[0]));
    CHECK(plain.scale == 0.5f && plain.minLod == 3 && plain.visible && plain.gated == 6);
    CHECK(plain.entries[0] == 4.0f && plain.entries[1] == 3.0f);
    CHECK(plain.table == 9.0f && plain.sizes == 1.0f && plain.maybe == -1.0f);

    // 레벨 본문의 보통 Actor다.
    Array<ObjectHandle> actors(scene.env.allocator);
    REQUIRE(world.With<Level>(north.level.Level(), [&](Level& value) noexcept {
        (void)actors.TryAppend(value.Actors());
    }));
    usize found = 0;
    for (const ObjectHandle actor : actors) {
        const ObjectHandle own = FindComponent<PlatformProbe>(world, actor);
        if (!world.With<SaveActor>(actor, [](SaveActor&) noexcept {}) || own.IsNull()) {
            continue;
        }

        ++found;
        CHECK(ReadPlatforms(world, own).scale == 0.3f);
    }

    CHECK(found == 1);
    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
}

// 추가 중첩 층의 플랫폼별 값(주소가 [G, …]인 덮어쓰기 — Docs/Design/VirtualTexture 5.4절): 층의
// probe를 바꾼 배치도 쿠킹하면 대상 프로파일의 값이다.
TEST(PrefabSubsystem_NestedPlatformValuesCookToTarget) {
    PlacementScene scene("prefab-subsystem-nested-platforms");
    REQUIRE(scene.ready);
    PlatformNames names(scene.names);
    REQUIRE(AuthorPlatformPrefab(scene, names));
    Guid holderNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
    const Guid lampNode = EntityOf(*scene.author, scene.authored);
    const auto edit = [](World& world, ObjectHandle actor, void* user) noexcept {
        auto changed = world.With<PlatformProbe>(
            FindComponent<PlatformProbe>(world, actor), [&](PlatformProbe& value) noexcept {
                return ChangePlatforms(value, *static_cast<const PlatformNames*>(user),
                                       world.Objects().ObjectAllocator());
            });
        return changed && changed.Value();
    };
    REQUIRE(SaveNestedPlacementLevel(scene, PrefabId, lampNode, false, false, edit, &names));

    GameScene game(scene);
    REQUIRE(game.extraPrefabs.TryPushBack(HolderId));
    REQUIRE(game.Start());
    LoadRecord north;
    auto ticket = game.Request(north, NorthInstance);
    REQUIRE(ticket);
    REQUIRE(game.Run(north, north));
    REQUIRE(north.error == ErrorCode::None);
    CHECK(north.level.FailedPlacements() == 0);
    PrefabWorld& owner = *game.prefabs->Prefabs();
    const PrefabInstanceId id =
        owner.FindInstanceByGuid(PrefabInstanceKey(NorthInstance, FirstInstance));
    const Guid layer[] = {NestedLayerNode};
    auto layerActor = FindPrefabNode(owner, id, layer, lampNode);
    REQUIRE(layerActor);
    CHECK(IsChanged(
        ReadPlatforms(*game.world, FindComponent<PlatformProbe>(*game.world, layerActor.Value()))));
    REQUIRE(game.loader->UnloadLevel(Move(north.level)));
}

// 배치가 더한 노드의 Record가 깨졌으면 쿠킹이 실패한다(5.4절 6 — 기본값을 조용히 쓰지 않는다).
TEST(LevelCook_BrokenPlatformRecordFails) {
    PlacementScene scene("level-cook-broken-platform");
    REQUIRE(scene.ready);
    const PlatformNames names(scene.names);
    REQUIRE(AuthorPlatformPrefab(scene, names));
    REQUIRE(SavePlatformLevel(scene, names));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    PrefabOverrideSet& set = element.Get<PrefabPlacement>()->overrides;
    REQUIRE(set.added.Size() == 1);
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    {
        auto whole = element.TryClone(scene.env.allocator);
        REQUIRE(whole);
        CookOutput out(scene.env.allocator);
        CookCall call(scene, out);
        REQUIRE(call.Prepare(LevelId));
        CHECK(cook.prefab.CookPlacement(call.context, whole.Value()));
    }

    // 덮어쓴 값의 이름 앞에 있는 길이(U32)를 크게 만든다.
    Array<uint8>& record = set.added[0].record;
    const StringView key = "Windows";
    usize found = 0;
    for (usize at = sizeof(uint32); found == 0 && at + key.ByteCount() <= record.Size(); ++at) {
        if (StringView(reinterpret_cast<const char*>(record.Data()) + at, key.ByteCount()) == key) {
            found = at;
        }
    }

    REQUIRE(found != 0);
    record[found - 1] = 0x7f;
    CookOutput out(scene.env.allocator);
    CookCall call(scene, out);
    REQUIRE(call.Prepare(LevelId));
    CHECK(!cook.prefab.CookPlacement(call.context, element));
}

} // namespace rocks::prefab_subsystem_tests_file
