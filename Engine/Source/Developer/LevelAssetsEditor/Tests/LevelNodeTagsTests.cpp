// 레벨 본문 노드의 색인 태그 시험이다(Docs/Design/Terrain 3.10.4절 TN4d): 저장이 노드 타입의 hook이
// 낸 태그를 레벨 패키지 색인 태그에 넣고(중복은 하나), 다시 저장하면 바뀐 값과 없어진 노드를
// 따르며, 상위 타입에 등록한 hook은 하위 타입 노드에도 쓰인다. 예약 키와 hook 오류는 저장을
// 거부하고, 사본 저장은 필드를 되돌린다.
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
namespace level_node_tags_tests_file {

namespace {

constexpr uint64 NodeTagsMainId = 5461;
constexpr StringView NodeTagsKey = "Fixture.Caption";
constexpr StringView NodeTagsActorKey = "Fixture.Actor";
constexpr StringView NodeTagsActorValue = "yes";
// 이 글이면 hook이 예약 키를 내거나 실패한다.
constexpr StringView NodeTagsReservedCaption = "reserved";
constexpr StringView NodeTagsFailingCaption = "failing";

// SaveActor의 caption을 태그로 낸다(빈 글은 내지 않는다).
Result<void> NodeTagsOfSaveActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle node, AssetTagSink& sink) noexcept {
    auto borrowed = registry.Resolve<SaveActor>(access, node);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto actor = borrowed.Value().Get();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    const StringView caption = actor.Value()->caption.View();
    if (caption == NodeTagsFailingCaption) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    if (caption == NodeTagsReservedCaption) {
        return sink.Add(LevelObjectsTagKey, caption);
    }

    return caption.IsEmpty() ? Result<void>::Success() : sink.Add(NodeTagsKey, caption);
}

Result<void> NodeTagsOfActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle node, AssetTagSink& sink) noexcept {
    (void)registry;
    (void)access;
    (void)node;
    return sink.Add(NodeTagsActorKey, NodeTagsActorValue);
}

constexpr LevelNodeTagsHook NodeTagsSaveActorHook{&NodeTagsOfSaveActor};
constexpr LevelNodeTagsHook NodeTagsActorHook{&NodeTagsOfActor};

// 빈 레벨 하나를 편집 World에 연 장면이다(hook은 부르는 쪽이 등록한다).
struct NodeTagsScene {
    NodeTagsScene() noexcept
        : root("level-node-tags"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types) {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) || !root.made ||
            !project.ready || !project.Rebuild()) {
            return;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        if (!registered) {
            return;
        }

        registration = Move(registered.Value());
        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made) {
            return;
        }

        set = Move(made.Value());
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
        if (!set->Initialize() || !lock.Acquire(project.layout, 0) || !path ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(), FixedId(NodeTagsMainId))) {
            return;
        }

        WorldDesc desc;
        desc.name = "LevelNodeTags";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c4e54ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto opened = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!opened || !opened.Value()->Initialize()) {
            return;
        }

        world = Move(opened.Value());
        auto main = OpenLevel(env.allocator, *set, *world, FixedId(NodeTagsMainId));
        if (!main) {
            return;
        }

        level = main.Value().level;
        ready = true;
    }

    ObjectHandle Spawn(StringView caption) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<SaveActor>(params);
        CHECK(actor);
        if (!actor) {
            return ObjectHandle{};
        }

        SetCaption(actor.Value(), caption);
        return actor.Value();
    }

    void SetCaption(ObjectHandle actor, StringView caption) noexcept {
        CHECK(world->With<SaveActor>(
            actor, [&](SaveActor& value) noexcept { return value.caption.TryAssign(caption); }));
    }

    Result<LevelSaveResult> Save() noexcept {
        return SaveLevel(env.allocator, *set, lock, *world, level, FixedId(NodeTagsMainId));
    }

    // 색인의 레벨 패키지에 key 태그가 몇 개이고 그중 value가 있는지다.
    usize CountTags(StringView key) noexcept {
        auto entry = project.index.FindById(FixedId(NodeTagsMainId));
        CHECK(entry);
        usize count = 0;
        if (entry) {
            for (const PackageTag& tag : entry.Value()->tags) {
                count += tag.key.View() == key ? 1 : 0;
            }
        }

        return count;
    }

    bool HasTag(StringView key, StringView value) noexcept {
        auto entry = project.index.FindById(FixedId(NodeTagsMainId));
        if (!entry) {
            return false;
        }

        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == key && tag.value.View() == value) {
                return true;
            }
        }

        return false;
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    UniquePtr<World> world;
    ObjectHandle level{};
    bool ready = false;
};

} // namespace

// 저장이 태그를 내고(같은 값은 하나), 다시 저장하면 바뀐 값과 없어진 노드를 따른다.
TEST(LevelNodeTags_SaveWritesNodeTags) {
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(hook);
    const ObjectHandle first = scene.Spawn("alpha");
    const ObjectHandle second = scene.Spawn("alpha");
    scene.Spawn("beta");
    scene.Spawn("");
    REQUIRE(scene.Save());
    CHECK(scene.CountTags(NodeTagsKey) == 2);
    CHECK(scene.HasTag(NodeTagsKey, "alpha") && scene.HasTag(NodeTagsKey, "beta"));
    CHECK(scene.CountTags(LevelActorsTagKey) == 1);

    scene.SetCaption(first, "gamma");
    REQUIRE(scene.world->DestroyActor(second));
    REQUIRE(scene.world->Settle());
    REQUIRE(scene.Save());
    CHECK(scene.CountTags(NodeTagsKey) == 2);
    CHECK(scene.HasTag(NodeTagsKey, "gamma") && scene.HasTag(NodeTagsKey, "beta"));
    REQUIRE(scene.world->Shutdown());
}

// 상위 타입 hook은 하위 타입 노드에 쓰이고, 하위 타입을 따로 등록하면 그것만 부른다.
TEST(LevelNodeTags_NearestTypeHook) {
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    CHECK(RegisterLevelNodeTags(scene.hooks, TypeId{}, NodeTagsActorHook).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(RegisterLevelNodeTags(scene.hooks, GeneratedType<Actor>::Id(), LevelNodeTagsHook{})
              .Error() == ErrorCode::InvalidArgument);
    const ObjectHandle nodes[] = {scene.Spawn("alpha")};
    auto base = RegisterLevelNodeTags(scene.hooks, GeneratedType<Actor>::Id(), NodeTagsActorHook);
    REQUIRE(base);
    AssetTagSink inherited(scene.env.allocator);
    REQUIRE(CollectLevelNodeTags(scene.env.allocator, scene.hooks, scene.world->Objects(),
                                 scene.world->Access(), nodes, inherited));
    REQUIRE(inherited.Tags().Size() == 1);
    CHECK(inherited.Tags()[0].key.View() == NodeTagsActorKey);

    auto derived =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(derived);
    AssetTagSink nearest(scene.env.allocator);
    REQUIRE(CollectLevelNodeTags(scene.env.allocator, scene.hooks, scene.world->Objects(),
                                 scene.world->Access(), nodes, nearest));
    REQUIRE(nearest.Tags().Size() == 1);
    CHECK(nearest.Tags()[0].key.View() == NodeTagsKey);
    REQUIRE(scene.world->Shutdown());
}

// 예약 키와 hook 오류는 저장을 거부하고 앞 저장의 태그가 남는다.
TEST(LevelNodeTags_RejectsReservedKeysAndHookErrors) {
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(hook);
    const ObjectHandle actor = scene.Spawn("alpha");
    REQUIRE(scene.Save());
    scene.SetCaption(actor, NodeTagsReservedCaption);
    CHECK(scene.Save().Error() == ErrorCode::InvalidArgument);
    scene.SetCaption(actor, NodeTagsFailingCaption);
    CHECK(scene.Save().Error() == ErrorCode::Cancelled);
    CHECK(scene.CountTags(NodeTagsKey) == 1 && scene.HasTag(NodeTagsKey, "alpha"));
    scene.SetCaption(actor, "beta");
    REQUIRE(scene.Save());
    CHECK(scene.CountTags(NodeTagsKey) == 1 && scene.HasTag(NodeTagsKey, "beta"));
    REQUIRE(scene.world->Shutdown());
}

// 사본 저장은 LevelAsset::nodeTags를 저장한 값으로 되돌린다.
TEST(LevelNodeTags_CopyRestoresField) {
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(hook);
    const ObjectHandle actor = scene.Spawn("alpha");
    REQUIRE(scene.Save());
    scene.SetCaption(actor, "beta");
    String copyPath(scene.env.allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Main.rasset"));
    REQUIRE(SaveLevelCopy(scene.env.allocator, *scene.set, *scene.world, scene.level,
                          FixedId(NodeTagsMainId), copyPath.View()));
    bool restored = false;
    (void)WithBorrow<LevelAsset>(scene.set->Registry(),
                                 RepresentativeOf(*scene.set, NodeTagsMainId),
                                 [&](LevelAsset& asset) noexcept {
                                     restored = asset.nodeTags.Size() == 1 &&
                                                asset.nodeTags[0].key.View() == NodeTagsKey &&
                                                asset.nodeTags[0].value.View() == "alpha";
                                     return true;
                                 });
    CHECK(restored);
    REQUIRE(scene.world->Shutdown());
}

} // namespace level_node_tags_tests_file
