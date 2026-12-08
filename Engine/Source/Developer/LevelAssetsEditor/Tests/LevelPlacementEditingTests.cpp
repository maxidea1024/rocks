#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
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
// 오류)가 있으면 패키지를 읽기 전용으로 둔다(편입은 성공).

namespace rocks::level_placement_editing_tests_file {

using namespace editor_set_test;
using world_fixture::SavePlacement;

namespace {

constexpr uint64 MainId = 5462;
constexpr int32 SyncedValue = 5;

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
Result<void> SyncOne(World&, ObjectHandle, Array<InstancedStruct<>>& out, void* user) noexcept {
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
        // spawn hook 오류: 편입은 성공하고 배치 전부가 실패 수 — 읽기 전용.
        EditorPackageSet other(env.allocator, config);
        REQUIRE(other.Initialize());
        UniquePtr<World> world = MakeEditorWorld(env, 3);
        REQUIRE(world.Get() != nullptr);
        PlacementHooks state(env);
        state.spawnError = ErrorCode::OutOfMemory;
        REQUIRE(Bind(*world, state, false));
        auto main = OpenLevel(env.allocator, other, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 1 && main.Value().readOnly);
        const EditorPackageInfo* info = other.Find(FixedId(MainId));
        REQUIRE(info != nullptr);
        CHECK(info->readOnly);
        REQUIRE(world->Shutdown());
    }

    {
        // hook이 없는 World: 배치를 펼치지 않고 읽기 전용(저장이 그 배치를 지우지 않게).
        EditorPackageSet other(env.allocator, config);
        REQUIRE(other.Initialize());
        UniquePtr<World> world = MakeEditorWorld(env, 4);
        REQUIRE(world.Get() != nullptr);
        auto main = OpenLevel(env.allocator, other, *world, FixedId(MainId));
        REQUIRE(main);
        CHECK(main.Value().failedPlacements == 1 && main.Value().readOnly);
        CHECK(FirstValue(*world, main.Value().level) == SyncedValue);
        REQUIRE(world->Shutdown());
    }
}

} // namespace rocks::level_placement_editing_tests_file
