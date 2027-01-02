// 레벨 본문 노드의 색인 태그 시험이다(Docs/Design/Terrain 3.10.4절 TN4d): 저장이 노드 타입의 hook이
// 낸 태그를 레벨 패키지 색인 태그에 넣고(중복은 하나), 다시 저장하면 바뀐 값과 없어진 노드를
// 따르며, 상위 타입에 등록한 hook은 하위 타입 노드에도 쓰인다. 예약 키와 hook 오류는 저장을
// 거부하고, 사본 저장은 사본에 새 태그를 쓰고 필드를 되돌린다. 에셋 값 태그는 본문에 없는 에셋도
// Hard 의존으로 만들고, 묶음 복제에서 함께 복사한 에셋의 사본 id가 된다.
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include "LevelStreamingTestSupport.h"
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/ChildTemplateFixture.generated.h>
#include <WorldTestFixtures/ChildTemplateFixture.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
namespace level_node_tags_tests_file {

namespace {

constexpr uint64 NodeTagsMainId = 5461;
constexpr uint64 NodeTagsMainCopyId = 5462;
constexpr uint64 NodeTagsLeafCopyId = 5463;
constexpr StringView NodeTagsKey = "Fixture.Caption";
constexpr StringView NodeTagsActorKey = "Fixture.Actor";
constexpr StringView NodeTagsActorValue = "yes";
constexpr StringView NodeTagsAssetKey = "Fixture.Asset";
// 이 글이면 hook이 Leaf 에셋을 값으로 낸다(노드의 필드에는 없는 에셋이다).
constexpr StringView NodeTagsAssetCaption = "asset";
// 이 글이면 hook이 Leaf를 원본으로 한 파생 에셋의 레시피를 낸다.
constexpr StringView NodeTagsDerivedCaption = "derived";
constexpr StringView NodeTagsDerivedKey = "DerivedAsset.Fixture";
constexpr StringView NodeTagsDerivedValue = "0:grass";
// 이 글이면 hook이 예약 키를 내거나 실패한다.
constexpr StringView NodeTagsReservedCaption = "reserved";
constexpr StringView NodeTagsFailingCaption = "failing";

// SaveActor의 caption을 태그로 낸다(빈 글은 내지 않는다).
Result<void> NodeTagsOfSaveActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle node, LevelNodeTagSink& sink) noexcept {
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

    if (caption == NodeTagsAssetCaption) {
        return sink.AddAsset(NodeTagsAssetKey, FixedId(LeafId));
    }

    if (caption == NodeTagsDerivedCaption) {
        return sink.AddDerivedAsset({"Fixture", FixedId(LeafId), NodeTagsDerivedValue});
    }

    return caption.IsEmpty() ? Result<void>::Success() : sink.Add(NodeTagsKey, caption);
}

Result<void> NodeTagsOfActor(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle node, LevelNodeTagSink& sink) noexcept {
    (void)registry;
    (void)access;
    (void)node;
    return sink.Add(NodeTagsActorKey, NodeTagsActorValue);
}

// 묶음 원본 대표 객체 찾기와 bulk 읽기다(세션과 같은 꼴 — 열린 패키지).
Result<ObjectHandle> NodeTagsGroupSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

Result<Span<const uint8>> NodeTagsGroupBulk(void* user, AssetId original,
                                            const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

constexpr LevelNodeTagsHook NodeTagsSaveActorHook{&NodeTagsOfSaveActor};
constexpr LevelNodeTagsHook NodeTagsActorHook{&NodeTagsOfActor};

// 빈 레벨 하나를 편집 World에 연 장면이다(hook은 부르는 쪽이 등록한다).
struct NodeTagsScene {
    NodeTagsScene() noexcept
        : root("level-node-tags"), project(env.allocator, root.Root()), sources(env.allocator),
          hooks(env.allocator, env.types) {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) ||
            !MakeSources(env, sources) || !root.made || !project.ready ||
            !project.files.AddFile("Leaf.rasset", sources.leaf.View()) || !project.Rebuild()) {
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

    // package의 색인 항목에 값이 asset id인 key 태그와 그 에셋의 Hard 의존이 있는지다.
    bool TagsAsset(uint64 package, StringView key, uint64 asset) noexcept {
        auto entry = project.index.FindById(FixedId(package));
        if (!entry) {
            return false;
        }

        bool tagged = false;
        for (const PackageTag& tag : entry.Value()->tags) {
            auto parsed = AssetId::TryParse(tag.value.View());
            tagged =
                tagged || (tag.key.View() == key && parsed && parsed.Value() == FixedId(asset));
        }

        return tagged && DependsHard(*entry.Value(), asset);
    }

    // package의 색인 항목에 원본이 asset인 파생 에셋 태그가 하나 있고 그 원본의 Hard 의존이
    // 있는지다.
    bool DerivesFrom(uint64 package, uint64 asset) noexcept {
        auto entry = project.index.FindById(FixedId(package));
        if (!entry) {
            return false;
        }

        usize count = 0;
        bool matches = false;
        for (const PackageTag& tag : entry.Value()->tags) {
            DerivedAssetRecipe recipe(env.allocator);
            auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
            CHECK(read);
            if (read && read.Value()) {
                ++count;
                matches = tag.key.View() == NodeTagsDerivedKey && recipe.source == FixedId(asset) &&
                          recipe.value.View() == NodeTagsDerivedValue;
            }
        }

        return count == 1 && matches && DependsHard(*entry.Value(), asset);
    }

    static bool DependsHard(const AssetIndexEntry& entry, uint64 asset) noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (dependency.asset == FixedId(asset) &&
                dependency.kind == PackageDependencyKind::Hard) {
                return true;
            }
        }

        return false;
    }

    AssetEnv env;
    TempProject root;
    Project project;
    Sources sources;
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
    LevelNodeTagSink inherited(scene.env.allocator);
    REQUIRE(CollectLevelNodeTags(scene.env.allocator, scene.hooks, scene.world->Objects(),
                                 scene.world->Access(), nodes, inherited));
    REQUIRE(inherited.Tags().Size() == 1);
    CHECK(inherited.Tags()[0].key.View() == NodeTagsActorKey);

    auto derived =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(derived);
    LevelNodeTagSink nearest(scene.env.allocator);
    REQUIRE(CollectLevelNodeTags(scene.env.allocator, scene.hooks, scene.world->Objects(),
                                 scene.world->Access(), nodes, nearest));
    REQUIRE(nearest.Tags().Size() == 1);
    CHECK(nearest.Tags()[0].key.View() == NodeTagsKey);
    REQUIRE(scene.world->Shutdown());
}

// 자식 Actor는 저장하지 않으므로 그 컴포넌트는 태그를 내지 못한다. 태그 hook을 가진 타입을 쓰는
// 클래스를 자식으로 두면 저장이 알린다.
TEST(LevelNodeTags_WarnsAboutChildActors) {
    using world_fixture::TemplatePartComponent;
    using world_fixture::TemplateTurretActor;
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook = RegisterLevelNodeTags(scene.hooks, GeneratedType<TemplatePartComponent>::Id(),
                                      NodeTagsActorHook);
    REQUIRE(hook);
    level_streaming_test::DescriptorLogs logs("child actors are not saved");
    REQUIRE(logs.started);
    const ObjectHandle actor = scene.Spawn("");
    auto mount = scene.world->AddComponent<ChildActorComponent>(actor);
    REQUIRE(mount);
    const auto saves = [&](TypeId type, uint32 expected) noexcept {
        logs.counter.warnings = 0;
        const bool set = scene.world
                             ->With<ChildActorComponent>(
                                 mount.Value(),
                                 [type](ChildActorComponent& value) noexcept {
                                     return value.SetChildActorClass(ClassRef<Actor>(type));
                                 })
                             .IsOk();
        // 저장은 미룬 파괴(바꾸기 전 클래스의 자식)가 남은 World를 거부한다.
        const bool saved = scene.world->Settle() && scene.Save();
        (void)logs.logs.Pump();
        return set && saved && logs.counter.warnings == expected;
    };
    CHECK(saves(TypeId{}, 0));
    CHECK(saves(ObjectTypeIdOf<Actor>(), 0));
    CHECK(saves(ObjectTypeIdOf<TemplateTurretActor>(), 1));
    CHECK(scene.CountTags(NodeTagsActorKey) == 0);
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

// 에셋 값 태그: 노드 필드에 없는 에셋도 레벨의 Hard 의존이 된다. 묶음 복제에서 함께 복사하면 사본의
// 태그·필드·Hard 의존이 모두 사본 id이고(원본은 그대로), 레벨만 복제하면 원본 에셋 id다.
TEST(LevelNodeTags_AssetValueFollowsGroupCopy) {
    constexpr uint64 AloneCopyId = 5464;
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(hook);
    scene.Spawn(NodeTagsAssetCaption);
    REQUIRE(scene.Save());
    CHECK(scene.CountTags(NodeTagsAssetKey) == 1);
    CHECK(scene.TagsAsset(NodeTagsMainId, NodeTagsAssetKey, LeafId));

    EditorPackageSet& set = *scene.set;
    REQUIRE(set.Open(FixedId(LeafId)));
    Array<PackageAssetRemap> table(scene.env.allocator);
    REQUIRE(table.TryPushBack({FixedId(NodeTagsMainId), FixedId(NodeTagsMainCopyId)}) &&
            table.TryPushBack({FixedId(LeafId), FixedId(NodeTagsLeafCopyId)}));
    table.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(scene.env.allocator, set.Registry(), access, scene.hooks,
                              table.View(), &NodeTagsGroupSource, &set, &NodeTagsGroupBulk);
    auto mainCopy = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Main");
    auto leafCopy = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Leaf");
    auto aloneCopy = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Alone");
    REQUIRE(mainCopy && leafCopy && aloneCopy);
    // 레벨을 먼저 쓴다(태그 대상 사본은 아직 없다).
    REQUIRE(set.Duplicate(FixedId(NodeTagsMainId), mainCopy.Value(), FixedId(NodeTagsMainCopyId),
                          table.View(), scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(LeafId), leafCopy.Value(), FixedId(NodeTagsLeafCopyId),
                          table.View(), scene.lock, nullptr, nullptr, &group));
    CHECK(scene.TagsAsset(NodeTagsMainCopyId, NodeTagsAssetKey, NodeTagsLeafCopyId));
    CHECK(!scene.TagsAsset(NodeTagsMainCopyId, NodeTagsAssetKey, LeafId));
    CHECK(scene.TagsAsset(NodeTagsMainId, NodeTagsAssetKey, LeafId));

    // 사본의 필드도 사본 id라 사본을 다시 저장해도 태그가 맞다.
    REQUIRE(set.Open(FixedId(NodeTagsMainCopyId)));
    bool remapped = false;
    (void)WithBorrow<LevelAsset>(
        set.Registry(), RepresentativeOf(set, NodeTagsMainCopyId), [&](LevelAsset& asset) noexcept {
            remapped = asset.nodeTags.Size() == 1 && asset.nodeTags[0].value.View().IsEmpty() &&
                       asset.nodeTags[0].asset.asset == FixedId(NodeTagsLeafCopyId);
            return true;
        });
    CHECK(remapped);

    REQUIRE(set.Duplicate(FixedId(NodeTagsMainId), aloneCopy.Value(), FixedId(AloneCopyId),
                          scene.lock));
    CHECK(scene.TagsAsset(AloneCopyId, NodeTagsAssetKey, LeafId));
    REQUIRE(scene.world->Shutdown());
}

// 파생 에셋 태그: 색인 글은 AssetTagSink와 같고 원본이 Hard 의존이 된다. 같은 레시피를 내는 노드가
// 여럿이어도 태그는 하나다. 묶음 복제의 사본은 복제한 원본의 레시피를 낸다.
TEST(LevelNodeTags_DerivedAssetFollowsGroupCopy) {
    NodeTagsScene scene;
    REQUIRE(scene.ready);
    auto hook =
        RegisterLevelNodeTags(scene.hooks, GeneratedType<SaveActor>::Id(), NodeTagsSaveActorHook);
    REQUIRE(hook);
    scene.Spawn(NodeTagsDerivedCaption);
    scene.Spawn(NodeTagsDerivedCaption);
    REQUIRE(scene.Save());
    CHECK(scene.DerivesFrom(NodeTagsMainId, LeafId));

    EditorPackageSet& set = *scene.set;
    REQUIRE(set.Open(FixedId(LeafId)));
    Array<PackageAssetRemap> table(scene.env.allocator);
    REQUIRE(table.TryPushBack({FixedId(NodeTagsMainId), FixedId(NodeTagsMainCopyId)}) &&
            table.TryPushBack({FixedId(LeafId), FixedId(NodeTagsLeafCopyId)}));
    table.Sort([](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
        return GuidLess(left.from.value, right.from.value);
    });
    const ObjectAccessContext access = set.Access();
    AssetDuplicateGroup group(scene.env.allocator, set.Registry(), access, scene.hooks,
                              table.View(), &NodeTagsGroupSource, &set, &NodeTagsGroupBulk);
    auto mainCopy = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Main");
    auto leafCopy = ParseLogicalPath(scene.env.allocator, "/Game/Kit/Leaf");
    REQUIRE(mainCopy && leafCopy);
    REQUIRE(set.Duplicate(FixedId(NodeTagsMainId), mainCopy.Value(), FixedId(NodeTagsMainCopyId),
                          table.View(), scene.lock, nullptr, nullptr, &group));
    REQUIRE(set.Duplicate(FixedId(LeafId), leafCopy.Value(), FixedId(NodeTagsLeafCopyId),
                          table.View(), scene.lock, nullptr, nullptr, &group));
    CHECK(scene.DerivesFrom(NodeTagsMainCopyId, NodeTagsLeafCopyId));
    CHECK(scene.DerivesFrom(NodeTagsMainId, LeafId));
    REQUIRE(scene.world->Shutdown());
}

// sink의 검사: 접두사는 AddDerivedAsset만 쓰고, 값 상한은 색인에 적힐 글로 잰다.
TEST(LevelNodeTags_DerivedAssetLimits) {
    constexpr usize SourceBytes = 37;
    SystemAllocator allocator;
    LevelNodeTagSink sink(allocator);
    CHECK(sink.Add(NodeTagsDerivedKey, "x").Error() == ErrorCode::InvalidArgument);
    CHECK(sink.AddAsset(NodeTagsDerivedKey, FixedId(LeafId)).Error() == ErrorCode::InvalidArgument);
    CHECK(sink.AddDerivedAsset({"Fixture", AssetId{}, ""}).Error() == ErrorCode::InvalidArgument);
    Array<char> text(allocator);
    REQUIRE(text.TryResize(PackageMaxStringBytes - SourceBytes));
    for (char& character : text) {
        character = 'a';
    }

    CHECK(sink.AddDerivedAsset({"Fixture", FixedId(LeafId), StringView(text.Data(), text.Size())}));
    REQUIRE(text.TryPushBack('a'));
    CHECK(sink.AddDerivedAsset({"Fixture", FixedId(LeafId), StringView(text.Data(), text.Size())})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(sink.Tags().Size() == 1);
}

// 사본 저장은 사본에 새 태그를 쓰고 LevelAsset::nodeTags를 저장한 값으로 되돌린다.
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
    CHECK(restored && scene.CountTags(NodeTagsKey) == 1 && scene.HasTag(NodeTagsKey, "alpha"));

    // 사본을 다른 집합이 열면 새 태그다.
    EditorPackageSetConfig config = Config(scene.env, scene.project);
    config.hooks = &scene.hooks;
    EditorPackageSet other(scene.env.allocator, config);
    REQUIRE(other.Initialize());
    auto mainPath = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Main");
    REQUIRE(mainPath);
    const PackageFingerprint original = scene.set->Find(FixedId(NodeTagsMainId))->fingerprint;
    REQUIRE(
        other.OpenFromCopy(FixedId(NodeTagsMainId), copyPath.View(), mainPath.Value(), &original));
    bool copied = false;
    (void)WithBorrow<LevelAsset>(
        other.Registry(), RepresentativeOf(other, NodeTagsMainId), [&](LevelAsset& asset) noexcept {
            copied = asset.nodeTags.Size() == 1 && asset.nodeTags[0].key.View() == NodeTagsKey &&
                     asset.nodeTags[0].value.View() == "beta";
            return true;
        });
    CHECK(copied);
    REQUIRE(scene.world->Shutdown());
}

} // namespace level_node_tags_tests_file
