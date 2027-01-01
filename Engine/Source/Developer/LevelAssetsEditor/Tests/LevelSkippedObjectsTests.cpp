#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 등록되지 않은 타입 때문에 뺀 것을 버릴 수 있는지의 판정 시험이다(Docs/Design/BuildTargets 3.15절
// BD65, LevelOpenResult::canRemoveSkipped): 뺀 객체와 그 빈자리뿐이면 버릴 수 있고, 저장하면 남은
// 것만 있는 레벨이 된다. 끊은 부착처럼 다른 까닭이 함께 있거나, 쓰기 보호된 패키지이거나, 레벨
// 인스턴스로 열면 버릴 수 없다. 저장한 클래스가 등록되지 않은 선언 subobject는 기본값으로 있고
// 읽기 전용이다. 저장한 클래스가 등록돼 있고 소유 클래스의 교체만 바뀌었으면 값을 그대로 읽는다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;
using world_fixture::SubobjectFancySceneComponent;
using world_fixture::SubobjectLogicComponent;
using world_fixture::SubobjectQuietLogicComponent;
using world_fixture::SubobjectSceneComponent;
using world_fixture::SubobjectSwapActor;
namespace level_skipped_objects_tests_file {

namespace {

constexpr uint64 SkippedLevelId = 5441;
constexpr Guid SkippedInstance{0x534b495050454400ull, 1};
// SubobjectActor 표의 항목 수다(root → part → logic).
constexpr usize SwappedCount = 3;

// 시험 프로젝트와 레벨 hook·쓰기 잠금이다. 저장하는 쪽은 fixture 타입을 모두 안다.
struct SkippedLevelScene {
    explicit SkippedLevelScene(const char* tag) noexcept
        : typed(env.Ready() && RegisterWorldTypes(env.modules) &&
                RegisterLevelAssetsTypes(env.modules) &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules)),
          root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          registration(RegisterLevelAssetHooks(hooks)) {
        config = Config(env, project);
        config.hooks = &hooks;
        ready = typed && root.made && project.ready && project.Rebuild() && registration.IsOk() &&
                static_cast<bool>(lock.Acquire(project.layout, 0));
    }

    AssetEnv env;
    bool typed = false;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Result<AssetTypeHookRegistration> registration;
    EditorPackageSetConfig config;
    AssetDatabaseLock lock;
    bool ready = false;
};

UniquePtr<World> MakeSkippedWorld(Allocator& allocator, TypeRegistry& types, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelSkippedObjects";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c534b50ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// fixture 모듈이 없는 프로그램의 타입이다. withOwner면 SubobjectSwapActor를 교체 없는 표로 등록한다
// (교체 형 둘은 없다 — 교체를 준 모듈만 사라진 것과 같다).
struct ReducedTypes {
    explicit ReducedTypes(bool withOwner) noexcept : types(allocator), modules(types, allocator) {
        registered = asset_test::RegisterAssetTestTypes(modules) && RegisterWorldTypes(modules) &&
                     RegisterLevelAssetsTypes(modules) && (!withOwner || RegisterOwner());
    }

    ~ReducedTypes() {
        while (tokenCount > 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Add(const TypeSchema& schema, RuntimeTypeOps ops) noexcept {
        auto token = types.Register(schema, Move(ops));
        if (!token) {
            return false;
        }

        tokens[tokenCount++] = token.Value();
        return true;
    }

    template <class T>
    bool Add() noexcept {
        return Add(GeneratedType<T>::Schema(), GeneratedType<T>::Ops());
    }

    bool RegisterOwner() noexcept {
        const TypeSchema& swap = GeneratedType<SubobjectSwapActor>::Schema();
        const TypeSchema& original = GeneratedType<SubobjectActor>::Schema();
        if (swap.subobjects.Size() != SwappedCount || original.subobjects.Size() != SwappedCount) {
            return false;
        }

        for (usize index = 0; index < SwappedCount; ++index) {
            entries[index] = swap.subobjects[index];
            entries[index].type = original.subobjects[index].type;
        }

        TypeSchema schema = swap;
        schema.subobjects = Span<const SubobjectSchema>(entries, SwappedCount);
        RuntimeTypeOps ops = GeneratedType<SubobjectSwapActor>::Ops();
        ops.initSubobjectDefaults = nullptr;
        return Add<SubobjectSceneComponent>() && Add<SubobjectLogicComponent>() &&
               Add<SubobjectActor>() && Add(schema, Move(ops));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    SubobjectSchema entries[SwappedCount];
    TypeRegistrationToken tokens[6];
    usize tokenCount = 0;
    bool registered = false;
};

// 새 레벨을 만들어 build(World, Level)로 채우고 저장한다. 집합과 World는 돌아오기 전에 닫힌다.
template <class Build>
bool SaveSkippedLevel(SkippedLevelScene& scene, Build&& build) noexcept {
    Allocator& allocator = scene.env.allocator;
    EditorPackageSet set(allocator, scene.config);
    UniquePtr<World> world = MakeSkippedWorld(allocator, scene.env.types, 1);
    auto path = ParseLogicalPath(allocator, "/Game/Maps/Skipped");
    if (!set.Initialize() || world.Get() == nullptr || !path ||
        !NewLevelAsset(allocator, set, scene.env.types, path.Value(), FixedId(SkippedLevelId))) {
        return false;
    }

    auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId));
    return opened && build(*world, opened.Value().level) &&
           SaveLevel(allocator, set, scene.lock, *world, opened.Value().level,
                     FixedId(SkippedLevelId));
}

SpawnParams In(ObjectHandle level) noexcept {
    SpawnParams params;
    params.level = level;
    return params;
}

} // namespace

// 뺀 객체뿐이면 버릴 수 있다. 읽기 전용을 풀지 않으면 저장이 거부된다. 풀고 저장하면 남은 Actor만
// 있고, 모든 타입을 아는 프로그램으로 열어도 뺀 것은 없다.
TEST(LevelEditing_RemovesSkippedObjects) {
    SkippedLevelScene scene("level-skipped-remove");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    REQUIRE(SaveSkippedLevel(scene, [](World& world, ObjectHandle level) noexcept {
        auto plain = world.SpawnActor<Actor>(In(level));
        auto unknown = world.SpawnActor<SaveActor>(In(level));
        // 보통 Actor의 하나뿐인 component이자 root가 모르는 타입이다.
        auto part = plain ? world.AddComponent<SaveComponent>(plain.Value())
                          : Result<ObjectHandle>::Failure(plain.Error());
        return unknown && part &&
               world
                   .With<Actor>(plain.Value(),
                                [&](Actor& value) noexcept {
                                    return static_cast<bool>(value.SetRootComponent(part.Value()));
                                })
                   .IsOk();
    }));

    ReducedTypes reduced(false);
    REQUIRE(reduced.registered);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 2);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId));
        REQUIRE(opened);
        const LevelOpenResult& result = opened.Value();
        // 뺀 둘은 skippedObjects가 센다. 정리한 자리는 레벨의 목록에 남은 SaveActor의 것 하나다.
        // Actor의 component 목록은 읽을 때 빈자리를 빼고, root는 null이 된다.
        CHECK(result.skippedObjects == 2 && result.droppedEntries == 1 &&
              result.skippedRecords == 0);
        CHECK(result.readOnly && result.canRemoveSkipped);
        CHECK(set.Find(FixedId(SkippedLevelId))->readOnly);
        CHECK(
            !SaveLevel(allocator, set, scene.lock, *world, result.level, FixedId(SkippedLevelId)));

        REQUIRE(set.ClearReadOnly(FixedId(SkippedLevelId)));
        auto saved =
            SaveLevel(allocator, set, scene.lock, *world, result.level, FixedId(SkippedLevelId));
        REQUIRE(saved);
        CHECK(saved.Value().actors == 2);
    }

    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeSkippedWorld(allocator, scene.env.types, 3);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().actors == 2 && !opened.Value().readOnly &&
          !opened.Value().canRemoveSkipped);
}

// 다른 까닭이 함께 있으면 버릴 수 없다: Static 자식이 Movable 부모에 붙은 부착은 편입이 끊는다.
// 쓰기 보호된 패키지와 레벨 인스턴스로 연 것도 같다.
TEST(LevelEditing_KeepsSkippedObjectsForOtherReasons) {
    SkippedLevelScene scene("level-skipped-reasons");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    ReducedTypes reduced(false);
    REQUIRE(reduced.registered);
    REQUIRE(SaveSkippedLevel(scene, [](World& world, ObjectHandle level) noexcept {
        return world.SpawnActor<SaveActor>(In(level)).IsOk();
    }));
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        REQUIRE(set.Open(FixedId(SkippedLevelId)));
        REQUIRE(set.MarkWriteProtected(FixedId(SkippedLevelId)));
        UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 4);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().skippedObjects != 0 && !opened.Value().canRemoveSkipped);
    }

    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 5);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevelInstance(allocator, set, *world, FixedId(SkippedLevelId),
                                        {.instance = SkippedInstance}, nullptr);
        REQUIRE(opened);
        CHECK(opened.Value().skippedObjects != 0 && opened.Value().readOnly &&
              !opened.Value().canRemoveSkipped);
        CHECK(!set.Find(FixedId(SkippedLevelId))->readOnly);
    }

    SkippedLevelScene broken("level-skipped-broken");
    REQUIRE(broken.ready);
    REQUIRE(SaveSkippedLevel(broken, [](World& world, ObjectHandle level) noexcept {
        auto plain = world.SpawnActor<Actor>(In(level));
        auto unknown = world.SpawnActor<SaveActor>(In(level));
        if (!plain || !unknown) {
            return false;
        }

        auto parent = world.AddComponent<SceneComponent>(plain.Value());
        auto child = world.AddComponent<SceneComponent>(plain.Value());
        if (!parent || !child) {
            return false;
        }

        // 붙인 뒤 자식만 Static으로 바꾼다.
        auto attached =
            world.With<SceneComponent>(child.Value(), [&](SceneComponent& value) noexcept {
                const bool done = static_cast<bool>(value.AttachTo(parent.Value()));
                value.SetMobility(ComponentMobility::Static);
                return done;
            });
        return attached && attached.Value();
    }));
    EditorPackageSet set(broken.env.allocator, broken.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 6);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(broken.env.allocator, set, *world, FixedId(SkippedLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().skippedObjects != 0 && opened.Value().readOnly &&
          !opened.Value().canRemoveSkipped);
}

// 선언 subobject를 저장한 클래스가 등록되지 않았으면 객체는 소유 클래스의 기본값으로 있고, 그 수를
// 세어 읽기 전용으로 연다(저장이 값을 조용히 지우지 않게). 타입 번호도 알린다. 버리기로 하면 저장할
// 수 있다.
TEST(LevelEditing_SkippedSubobjectRecords) {
    SkippedLevelScene scene("level-skipped-records");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    REQUIRE(SaveSkippedLevel(scene, [](World& world, ObjectHandle level) noexcept {
        return world.SpawnActor<SubobjectSwapActor>(In(level)).IsOk();
    }));

    ReducedTypes reduced(true);
    REQUIRE(reduced.registered);
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 7);
    REQUIRE(world.Get() != nullptr);
    Array<TypeId> types(allocator);
    auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId), nullptr, true, &types);
    REQUIRE(opened);
    const LevelOpenResult& result = opened.Value();
    CHECK(result.skippedRecords == SwappedCount && result.skippedObjects == 0 &&
          result.actors == 2);
    CHECK(result.readOnly && result.canRemoveSkipped);
    REQUIRE(types.Size() == 2);
    for (const TypeId& type : types) {
        CHECK(type == GeneratedType<SubobjectFancySceneComponent>::Id() ||
              type == GeneratedType<SubobjectQuietLogicComponent>::Id());
    }

    CHECK(!(types[0] == types[1]));
    REQUIRE(set.ClearReadOnly(FixedId(SkippedLevelId)));
    REQUIRE(SaveLevel(allocator, set, scene.lock, *world, result.level, FixedId(SkippedLevelId)));

    UniquePtr<World> again = MakeSkippedWorld(reduced.allocator, reduced.types, 8);
    REQUIRE(again.Get() != nullptr);
    EditorPackageSet reopened(allocator, scene.config);
    REQUIRE(reopened.Initialize());
    auto clean = OpenLevel(allocator, reopened, *again, FixedId(SkippedLevelId));
    REQUIRE(clean);
    CHECK(clean.Value().skippedRecords == 0 && !clean.Value().readOnly);
}

// 저장한 클래스는 있는데 소유 클래스가 그것을 더 쓰지 않으면(SubobjectClass 교체를 뺐다) 저장한
// 값을 지금 클래스로 읽는다. 본문 타입 표에는 저장한 클래스만 있으므로 검증이 그 행으로 찾아야
// 한다. 뺀 것이 없으니 고칠 수 있다.
TEST(LevelEditing_ReadsSubobjectsOfReplacedClass) {
    constexpr int32 AuthoredSetting = 41;
    SkippedLevelScene scene("level-replaced-records");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    REQUIRE(SaveSkippedLevel(scene, [&](World& world, ObjectHandle level) noexcept {
        auto actor = world.SpawnActor<SubobjectSwapActor>(In(level));
        if (!actor) {
            return false;
        }

        auto part = world.With<SubobjectSwapActor>(
            actor.Value(), [](SubobjectSwapActor& value) noexcept { return value.Part(); });
        return part &&
               world
                   .With<SubobjectSceneComponent>(part.Value(),
                                                  [&](SubobjectSceneComponent& value) noexcept {
                                                      value.setting = AuthoredSetting;
                                                  })
                   .IsOk();
    }));

    ReducedTypes reduced(true);
    REQUIRE(reduced.registered && reduced.Add<SubobjectFancySceneComponent>() &&
            reduced.Add<SubobjectQuietLogicComponent>());
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeSkippedWorld(reduced.allocator, reduced.types, 9);
    REQUIRE(world.Get() != nullptr);
    Array<TypeId> types(allocator);
    auto opened = OpenLevel(allocator, set, *world, FixedId(SkippedLevelId), nullptr, true, &types);
    REQUIRE(opened);
    CHECK(opened.Value().skippedRecords == 0 && opened.Value().skippedObjects == 0 &&
          types.IsEmpty());
    CHECK(!opened.Value().readOnly && !opened.Value().canRemoveSkipped);
    usize found = 0;
    world->ForEachActor([&](ObjectHandle handle) noexcept {
        auto part = world->With<SubobjectSwapActor>(
            handle, [](SubobjectSwapActor& value) noexcept { return value.Part(); });
        if (!part) {
            return;
        }

        auto kept = world->With<SubobjectSceneComponent>(
            part.Value(), [&](SubobjectSceneComponent& value) noexcept {
                return value.setting == AuthoredSetting;
            });
        found += kept && kept.Value() ? 1u : 0u;
    });
    CHECK(found == 1);
}

} // namespace level_skipped_objects_tests_file
