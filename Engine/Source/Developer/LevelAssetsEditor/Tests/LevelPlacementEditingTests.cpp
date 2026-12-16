#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 배치 기록의 편집기 저장·열기 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절
// PF5e1): 저장(SaveLevel·SaveLevelCopy)이 안전 지점 뒤에 배치 sync hook을 부르고(실패하면 저장
// 실패), 배치 원소(배열 원소 InstancedStruct) 안 Soft 값은 레벨의 Hard 의존이다.
// 열기(AdoptLevelBody) 는 편입 뒤 spawn hook에 원소를 넘기고, 펼치지 못한 배치(hook 없음·hook
// 오류)는 실패 수로 세되 패키지를 읽기 전용으로 두지 않는다(편입은 성공 — 저장이 원소를 그대로
// 둔다, Prefab 16.6a절). 레벨 복제는 배치 원소 타입의 다시
// 매기기 hook(RegisterLevelPlacementRemap — Prefab 14.9절)이 있어야 한다.

namespace rocks::level_placement_editing_tests_file {

using namespace editor_set_test;
using world_fixture::SavePlacement;

namespace {

constexpr uint64 MainId = 5462;
constexpr uint64 CopyId = 5463;
constexpr uint64 MissingCopyId = 5464;
constexpr int32 SyncedValue = 5;
// sync가 내는 배치 원소의 인스턴스 Guid다.
constexpr Guid PlacedInstance{0x91ace0000000000ull, 0x5};

UniquePtr<World> MakeEditorWorld(AssetEnv& env, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelPlacementEditing";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c50454ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// 배치 hook 상태다.
struct PlacementHooks {
    explicit PlacementHooks(AssetEnv& owner) noexcept : env(owner), elements(owner.allocator) {
    }

    AssetEnv& env;
    uint32 syncCalls = 0;
    uint32 spawnCalls = 0;
    Array<uint32> elements;
    // 오류가 None이 아니면 hook이 그 오류를 돌려준다.
    ErrorCode syncError = ErrorCode::None;
    ErrorCode spawnError = ErrorCode::None;
};

// Base를 가리키는 SavePlacement 하나를 낸다.
Result<void> SyncOne(World&, ObjectHandle, LevelPlacementSyncPurpose, Array<InstancedStruct<>>& out,
                     void* user) noexcept {
    PlacementHooks& hooks = *static_cast<PlacementHooks*>(user);
    ++hooks.syncCalls;
    if (hooks.syncError != ErrorCode::None) {
        return Result<void>::Failure(hooks.syncError);
    }

    InstancedStruct<> element;
    if (auto made = element.Emplace<SavePlacement>(hooks.env.types, hooks.env.allocator); !made) {
        return made;
    }

    SavePlacement* value = element.Get<SavePlacement>();
    value->value = SyncedValue;
    value->instance = PlacedInstance;
    if (auto assigned = value->asset.TryAssign(FixedId(BaseId), ""); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(element));
}

Result<uint32> SpawnAll(World&, ObjectHandle, Span<const uint32> elements, void* user) noexcept {
    PlacementHooks& hooks = *static_cast<PlacementHooks*>(user);
    ++hooks.spawnCalls;
    for (const uint32 element : elements) {
        (void)hooks.elements.TryPushBack(element);
    }

    if (hooks.spawnError != ErrorCode::None) {
        return Result<uint32>::Failure(hooks.spawnError);
    }

    return Result<uint32>::Success(0);
}

bool Bind(World& world, PlacementHooks& hooks, bool sync) noexcept {
    LevelPlacementHooks table;
    table.spawn = &SpawnAll;
    table.sync = sync ? &SyncOne : nullptr;
    table.user = &hooks;
    return world.BindLevelPlacementHooks(GeneratedType<SavePlacement>::Id(), table).IsOk();
}

// level의 첫 배치 원소 value다(없거나 SavePlacement가 아니면 -1).
int32 FirstValue(World& world, ObjectHandle level) noexcept {
    auto read = world.With<Level>(level, [](Level& value) noexcept {
        if (value.Placements().IsEmpty()) {
            return -1;
        }

        const SavePlacement* placement = value.Placements()[0].Get<SavePlacement>();
        return placement != nullptr ? placement->value : -1;
    });
    return read ? read.Value() : -1;
}

// level의 첫 배치 원소 인스턴스 Guid다(없으면 빈 Guid).
Guid FirstInstance(World& world, ObjectHandle level) noexcept {
    auto read = world.With<Level>(level, [](Level& value) noexcept {
        if (value.Placements().IsEmpty()) {
            return Guid{};
        }

        const SavePlacement* placement = value.Placements()[0].Get<SavePlacement>();
        return placement != nullptr ? placement->instance : Guid{};
    });
    return read ? read.Value() : Guid{};
}

// 복제 배치 hook이 원형 조회로 찾은 대표 객체 수다(시험 전용 전역 — 한 시험 안에서만 쓴다).
uint32 foundAssets = 0;

Result<Guid> PlacementInstance(const InstancedStruct<>& element) noexcept {
    const SavePlacement* placement = element.Get<SavePlacement>();
    if (placement == nullptr) {
        return Result<Guid>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Guid>::Success(placement->instance);
}

// 원소의 Soft 대상(Base — 레벨의 Hard 의존)을 원본 집합에서 찾는다.
Result<void> PlacementDerive(const EntityRemapAssets* assets, const InstancedStruct<>& element,
                             Guid, Array<EntityRemap>&) noexcept {
    if (assets == nullptr || assets->find == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = assets->find(assets->user, element.Get<SavePlacement>()->asset.asset);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    foundAssets += found.Value().IsNull() ? 0 : 1;
    return Result<void>::Success();
}

Result<void> PlacementApply(Allocator&, const EntityRemapAssets*, InstancedStruct<>& element,
                            Guid fresh, Span<const EntityRemap>) noexcept {
    element.Get<SavePlacement>()->instance = fresh;
    return Result<void>::Success();
}

constexpr EntityRemapPlacementHook PlacementRemap{&PlacementInstance, &PlacementDerive,
                                                  &PlacementApply};

} // namespace

TEST(LevelPlacementEditing_SaveSyncsAndOpenExpands) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("level-placement-editing");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));
    String copyPath(env.allocator);
    REQUIRE(copyPath.TryAssign(project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));

    {
        UniquePtr<World> world = MakeEditorWorld(env, 1);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        REQUIRE(Bind(*world, state, true));
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 0 && !main.Value().readOnly);
        const ObjectHandle level = main.Value().level;

        // sync 오류는 저장 실패다(두 저장 종류 모두 sync를 부른다).
        state.syncError = ErrorCode::InvalidArgument;
        CHECK(SaveLevel(env.allocator, set, lock, *world, level, FixedId(MainId)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(SaveLevelCopy(env.allocator, set, *world, level, FixedId(MainId), copyPath.View())
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(state.syncCalls == 2);
        CHECK(FirstValue(*world, level) == -1);

        state.syncError = ErrorCode::None;
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, level, FixedId(MainId)));
        CHECK(state.syncCalls == 3);
        CHECK(FirstValue(*world, level) == SyncedValue);

        // 배열 원소 InstancedStruct 안 Soft 값도 레벨의 Hard 의존이다(본문 Soft 쓰임 — 2.4절).
        auto entry = project.index.FindById(FixedId(MainId));
        REQUIRE(entry);
        bool baseHard = false;
        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            baseHard = baseHard || (dependency.asset == FixedId(BaseId) &&
                                    dependency.kind == PackageDependencyKind::Hard);
        }

        CHECK(baseHard);
        REQUIRE(world->Shutdown());
    }

    {
        // spawn hook이 묶인 World: 원소를 받아 펼치고 읽기 전용이 아니다.
        UniquePtr<World> world = MakeEditorWorld(env, 2);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        REQUIRE(Bind(*world, state, false));
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 0 && !main.Value().readOnly);
        CHECK(state.spawnCalls == 1);
        REQUIRE(state.elements.Size() == 1);
        CHECK(state.elements[0] == 0);
        CHECK(FirstValue(*world, main.Value().level) == SyncedValue);
        REQUIRE(world->Shutdown());
    }

    {
        // spawn hook 오류: 편입은 성공하고 배치 전부가 실패 수 — 읽기 전용은 아니다. sync 없는
        // 타입이라 저장이 원소를 그대로 둔다.
        EditorPackageSet other(env.allocator, config);
        REQUIRE(other.Initialize());
        UniquePtr<World> world = MakeEditorWorld(env, 3);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        state.spawnError = ErrorCode::OutOfMemory;
        REQUIRE(Bind(*world, state, false));
        auto main = OpenLevel(env.allocator, other, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 1 && !main.Value().readOnly);
        const EditorPackageInfo* info = other.Find(FixedId(MainId));
        REQUIRE(info != nullptr);
        CHECK(!info->readOnly);
        REQUIRE(world->SyncLevelPlacements(main.Value().level, LevelPlacementSyncPurpose::Save));
        CHECK(FirstValue(*world, main.Value().level) == SyncedValue);
        REQUIRE(world->Shutdown());
    }

    {
        // sync가 묶인 타입의 spawn hook 오류: hook이 어느 원소를 보관했는지 몰라 World가 저장
        // sync를 거부한다(DependencyFailed — hook sync를 부르지 않는다). Tryout 목적은 받는다.
        // SetLevelPlacements로 기록을 통째로 정하면 풀린다.
        EditorPackageSet other(env.allocator, config);
        REQUIRE(other.Initialize());
        UniquePtr<World> world = MakeEditorWorld(env, 5);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        state.spawnError = ErrorCode::OutOfMemory;
        REQUIRE(Bind(*world, state, true));
        auto main = OpenLevel(env.allocator, other, *world, FixedId(MainId));
        REQUIRE(main);
        const ObjectHandle level = main.Value().level;
        // 저장이 거부될 것이므로 열 때부터 읽기 전용이다.
        CHECK(main.Value().failedPlacements == 1 && main.Value().unkeptPlacements == 1 &&
              main.Value().readOnly);
        CHECK(world->GetUnkeptLevelPlacements(level).Value() == 1);
        CHECK(world->SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save).Error() ==
              ErrorCode::DependencyFailed);
        // 레벨 저장은 읽기 전용 패키지라 거부된다(sync까지 가지 않는다).
        CHECK(!SaveLevel(env.allocator, other, lock, *world, level, FixedId(MainId)));
        CHECK(state.syncCalls == 0);
        REQUIRE(world->SyncLevelPlacements(level, LevelPlacementSyncPurpose::Tryout));
        CHECK(state.syncCalls == 1);

        REQUIRE(world->SetLevelPlacements(level, Array<InstancedStruct<>>(env.allocator)));
        CHECK(world->GetUnkeptLevelPlacements(level).Value() == 0);
        REQUIRE(world->SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save));
        CHECK(state.syncCalls == 2);
        CHECK(FirstValue(*world, level) == SyncedValue);
        REQUIRE(world->Shutdown());
    }

    {
        // hook이 없는 World: 배치를 펼치지 않고 실패 수로 센다 — 읽기 전용은 아니고 sync가 원소를
        // 그대로 둔다(저장이 그 배치를 지우지 않는다).
        EditorPackageSet other(env.allocator, config);
        REQUIRE(other.Initialize());
        UniquePtr<World> world = MakeEditorWorld(env, 4);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, other, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 1 && !main.Value().readOnly);
        REQUIRE(world->SyncLevelPlacements(main.Value().level, LevelPlacementSyncPurpose::Save));
        CHECK(FirstValue(*world, main.Value().level) == SyncedValue);
        REQUIRE(world->Shutdown());
    }
}

// 레벨 복제(Prefab 14.9절): 배치 원소 타입의 다시 매기기 hook이 없으면 복제가 NotFound이고 사본이
// 없다. hook을 등록하면 사본 원소의 인스턴스 Guid가 DeriveGuid(DuplicatedPlacementDomain, 사본 id,
// 옛 값)이고, hook derive는 원소의 Soft 대상(레벨의 Hard 의존)을 원본 집합에서 찾는다. 등록 인자
// 오류는 InvalidArgument다.
TEST(LevelPlacementEditing_DuplicateNeedsPlacementRemap) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    Sources sources(env.allocator);
    REQUIRE(MakeSources(env, sources));
    TempProject root("level-placement-duplicate");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.files.Ready());
    REQUIRE(project.files.AddFile("Base.rasset", sources.base.View()));
    REQUIRE(project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto mainPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
    auto copyPath = ParseLogicalPath(env.allocator, "/Game/Maps/MainCopy");
    auto missingPath = ParseLogicalPath(env.allocator, "/Game/Maps/MainMissing");
    REQUIRE(mainPath && copyPath && missingPath);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, mainPath.Value(), FixedId(MainId)));
    {
        UniquePtr<World> world = MakeEditorWorld(env, 5);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        REQUIRE(Bind(*world, state, true));
        auto main = OpenLevel(env.allocator, set, *world, FixedId(MainId));
        REQUIRE(main);
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, main.Value().level, FixedId(MainId)));
        REQUIRE(world->Shutdown());
    }

    // hook 없는 배치 원소 타입: 복제 실패, 사본 없음.
    REQUIRE(set.Open(FixedId(MainId)));
    CHECK(
        set.Duplicate(FixedId(MainId), missingPath.Value(), FixedId(MissingCopyId), lock).Error() ==
        ErrorCode::NotFound);
    CHECK(set.Find(FixedId(MissingCopyId)) == nullptr);

    CHECK(RegisterLevelPlacementRemap(hooks, TypeId{}, PlacementRemap).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(RegisterLevelPlacementRemap(hooks, GeneratedType<SavePlacement>::Id(),
                                      EntityRemapPlacementHook{})
              .Error() == ErrorCode::InvalidArgument);
    auto remap =
        RegisterLevelPlacementRemap(hooks, GeneratedType<SavePlacement>::Id(), PlacementRemap);
    REQUIRE(remap);
    CHECK(RegisterLevelPlacementRemap(hooks, GeneratedType<SavePlacement>::Id(), PlacementRemap)
              .Error() == ErrorCode::AlreadyExists);
    foundAssets = 0;
    REQUIRE(set.Duplicate(FixedId(MainId), copyPath.Value(), FixedId(CopyId), lock));
    CHECK(foundAssets == 1);

    UniquePtr<World> world = MakeEditorWorld(env, 6);
    REQUIRE(world.Get() != nullptr);
    PlacementHooks state(env);
    REQUIRE(Bind(*world, state, false));
    auto original = OpenLevel(env.allocator, set, *world, FixedId(MainId));
    auto copy = OpenLevel(env.allocator, set, *world, FixedId(CopyId), nullptr, false);
    REQUIRE(original && copy);
    CHECK(FirstInstance(*world, original.Value().level) == PlacedInstance);
    CHECK(FirstInstance(*world, copy.Value().level) ==
          DeriveGuid(World::DuplicatedPlacementDomain, FixedId(CopyId).value, PlacedInstance));
    CHECK(FirstValue(*world, copy.Value().level) == SyncedValue);
    REQUIRE(world->Shutdown());
}

} // namespace rocks::level_placement_editing_tests_file
