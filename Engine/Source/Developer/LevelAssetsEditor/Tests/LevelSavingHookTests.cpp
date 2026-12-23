#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/LevelSavingFixture.generated.h>
#include <WorldTestFixtures/LevelSavingFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 저장·사본 저장·Tryout 복사가 레벨의 Component에 먼저 알리는지 본다(Docs/Design/LevelPackage
// 6.3절).
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::LevelSavingAct;
using world_fixture::LevelSavingActor;
using world_fixture::LevelSavingComponent;

namespace level_saving_hook_tests_file {

namespace {

constexpr uint64 LevelId = 5601;

UniquePtr<World> MakeSavingWorld(AssetEnv& env, WorldKind kind, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelSavingHook";
    desc.kind = kind;
    desc.context = {0x4c534847ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// entity의 LevelSavingComponent로 action을 부른다. 없으면 거짓이다.
template <class Action>
bool OnSaving(World& world, Guid entity, Action&& action) noexcept {
    auto component = world.With<LevelSavingActor>(
        world.FindActorByEntityId(entity),
        [](LevelSavingActor& value) noexcept { return value.Saving(); });
    return component && world.With<LevelSavingComponent>(component.Value(), action).IsOk();
}

int32 NoticesOf(World& world, Guid entity) noexcept {
    int32 count = -1;
    (void)OnSaving(world, entity,
                   [&](LevelSavingComponent& value) noexcept { count = value.notices; });
    return count;
}

} // namespace

TEST(LevelSavingHook_RunsBeforeSaveAndTryout) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-saving-hook");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.Rebuild());
    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    REQUIRE(registration);
    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    REQUIRE(set.Initialize());
    AssetDatabaseLock lock;
    REQUIRE(lock.Acquire(project.layout, 0));
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Saving");
    REQUIRE(path);
    REQUIRE(NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId)));

    Guid entity;
    {
        UniquePtr<World> world = MakeSavingWorld(env, WorldKind::Editor, 1);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(env.allocator, set, *world, FixedId(LevelId));
        REQUIRE(opened);
        const ObjectHandle level = opened.Value().level;
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<LevelSavingActor>(params);
        REQUIRE(actor);
        entity = world->GetEntityId(actor.Value());
        REQUIRE(SaveLevel(env.allocator, set, lock, *world, level, FixedId(LevelId)));
        CHECK(NoticesOf(*world, entity) == 1);

        // 알림이 실패하면 저장하지 않는다.
        REQUIRE(OnSaving(*world, entity, [](LevelSavingComponent& value) noexcept {
            value.act = LevelSavingAct::Fail;
        }));
        CHECK(SaveLevel(env.allocator, set, lock, *world, level, FixedId(LevelId)).Error() ==
              ErrorCode::NotReady);
        CHECK(SyncLevelsForTryout(*world).Error() == ErrorCode::NotReady);
        TryoutLevelBody body(env.allocator);
        CHECK(EncodeLevelForTryout(env.allocator, *world, level, nullptr, body).Error() ==
              ErrorCode::NotReady);
        REQUIRE(OnSaving(*world, entity, [](LevelSavingComponent& value) noexcept {
            value.act = LevelSavingAct::Count;
            value.notices = 0;
        }));

        // Tryout은 시작할 때와 레벨을 복사할 때 알린다. 복사본에 그 값이 있다.
        REQUIRE(SyncLevelsForTryout(*world));
        REQUIRE(EncodeLevelForTryout(env.allocator, *world, level, nullptr, body));
        UniquePtr<World> tryout = MakeSavingWorld(env, WorldKind::Tryout, 2);
        REQUIRE(tryout.Get() != nullptr);
        REQUIRE(AdoptTryoutLevel(env.allocator, *tryout, body, nullptr, nullptr));
        CHECK(NoticesOf(*tryout, entity) == 2);
        REQUIRE(tryout->Shutdown());

        // 자동 저장의 사본도 알린다.
        String copy(env.allocator);
        REQUIRE(copy.TryAssign(project.layout.SavedDirectory()) &&
                copy.TryAppend("/Autosaves/Game/Maps/Saving.rasset"));
        REQUIRE(SaveLevelCopy(env.allocator, set, *world, level, FixedId(LevelId), copy.View()));
        CHECK(NoticesOf(*world, entity) == 3);
        REQUIRE(world->Shutdown());
    }

    // 저장한 레벨에는 첫 저장의 값이 있다.
    UniquePtr<World> world = MakeSavingWorld(env, WorldKind::Editor, 3);
    REQUIRE(world.Get() != nullptr && OpenLevel(env.allocator, set, *world, FixedId(LevelId)));
    CHECK(NoticesOf(*world, entity) == 1);
    REQUIRE(world->Shutdown());
}

} // namespace level_saving_hook_tests_file
