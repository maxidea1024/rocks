#include "CookedLevelTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <ReflectionTestFixtures/ClassWithoutSubobject.h>
#include <World/Actor.generated.h>
#include <World/EntityRef.h>
#include <World/World.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 저장한 뒤 클래스에서 선언 Component를 지운 레벨의 열기·저장·쿠킹 시험이다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46절). 원래 클래스의 타입으로 저장하고, 선언을 뺀 클래스를 등록한
// 다른 타입 표로 연다. 그 Component의 부가 데이터 행은 버리고 다른 행은 그대로다.
using namespace rocks;
using namespace rocks::editor_set_test;
using reflection_fixture::ClassWithoutSubobject;
using world_fixture::CookedPayloadComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::NativeSubobjectActor;
namespace level_vanished_subobject_edit_tests_file {

namespace {

constexpr uint64 VanishedLevelId = 5440;
// 사라질 Component와 남는 Component의 부가 데이터다.
constexpr uint8 LostBytes[] = {0x31, 0x32};
constexpr uint8 KeptBytes[] = {0x41, 0x42, 0x43};

// 선언 part를 뺀 NativeSubobjectActor를 가진 타입 표다.
struct ChangedTypes {
    ChangedTypes() noexcept : types(allocator), modules(types, allocator) {
        ClassWithoutSubobject changed(allocator);
        registered = asset_test::RegisterAssetTestTypes(modules).IsOk() &&
                     RegisterWorldTypes(modules).IsOk() &&
                     RegisterLevelAssetsTypes(modules).IsOk() && Add<NativePayloadComponent>() &&
                     Add<CookedPayloadComponent>() && changed.Begin<NativeSubobjectActor>() &&
                     changed.Remove("part") &&
                     modules.RegisterIfAbsent(changed.Schema(), changed.Ops()).IsOk();
    }

    ~ChangedTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    bool Add() noexcept {
        return modules.RegisterIfAbsent(GeneratedType<T>::Schema(), GeneratedType<T>::Ops()).IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

UniquePtr<World> MakeWorld(Allocator& allocator, TypeRegistry& types, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelVanishedEdit";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c564544ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

template <class T>
bool SetPayload(World& world, ObjectHandle node, Span<const uint8> bytes) noexcept {
    return world
        .With<T>(node,
                 [&bytes](T& value) noexcept {
                     value.payload.Clear();
                     return value.payload.TryAppend(bytes);
                 })
        .IsOk();
}

template <class T>
bool HasPayload(World& world, ObjectHandle node, Span<const uint8> bytes) noexcept {
    bool same = false;
    (void)world.With<T>(node, [&](T& value) noexcept {
        same = value.payload.Size() == bytes.Size();
        for (usize index = 0; same && index < bytes.Size(); ++index) {
            same = value.payload[index] == bytes[index];
        }
    });
    return same;
}

// 시험 프로젝트와 저장한 레벨이다. lost는 선언 part의 행 키, kept는 더한 Component의 행 키다.
struct VanishedScene {
    VanishedScene() noexcept
        : root("level-vanished-edit"), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), lost(env.allocator), kept(env.allocator) {
        auto registered = RegisterLevelAssetHooks(hooks);
        ready = env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
                RegisterLevelAssetsTypes(env.modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk() &&
                root.made && project.ready && project.Rebuild() && registered &&
                lock.Acquire(project.layout, 0).IsOk();
        if (registered) {
            registration = Move(registered.Value());
        }

        config = Config(env, project);
        config.hooks = &hooks;
        changedConfig = config;
        changedConfig.types = &changed.types;
        ready = ready && changed.registered;
    }

    bool SaveOriginal() noexcept {
        EditorPackageSet set(env.allocator, config);
        UniquePtr<World> world = MakeWorld(env.allocator, env.types, 1);
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Vanished");
        if (!set.Initialize() || !world || !path ||
            !NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(VanishedLevelId))) {
            return false;
        }

        auto opened = OpenLevel(env.allocator, set, *world, FixedId(VanishedLevelId));
        if (!opened) {
            return false;
        }

        SpawnParams params;
        params.level = opened.Value().level;
        auto actor = world->SpawnActor<NativeSubobjectActor>(params);
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<CookedPayloadComponent>(actor.Value());
        ObjectHandle part;
        (void)world->With<NativeSubobjectActor>(
            actor.Value(),
            [&part](NativeSubobjectActor& value) noexcept { part = value.part.Handle(); });
        if (!added || !SetPayload<NativePayloadComponent>(*world, part, LostBytes) ||
            !SetPayload<CookedPayloadComponent>(*world, added.Value(), KeptBytes)) {
            return false;
        }

        auto lostRef = world->MakeEntityRef(env.allocator, part, params.level);
        auto keptRef = world->MakeEntityRef(env.allocator, added.Value(), params.level);
        if (!lostRef || !keptRef) {
            return false;
        }

        lost = Move(lostRef.Value());
        kept = Move(keptRef.Value());
        return SaveLevel(env.allocator, set, lock, *world, params.level, FixedId(VanishedLevelId))
            .IsOk();
    }

    // 원래 클래스로 열어 part의 값이 bytes인지 본다.
    void CheckOriginal(uint64 salt, Span<const uint8> bytes) noexcept {
        EditorPackageSet set(env.allocator, config);
        UniquePtr<World> world = MakeWorld(env.allocator, env.types, salt);
        REQUIRE(set.Initialize() && world);
        auto opened = OpenLevel(env.allocator, set, *world, FixedId(VanishedLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().vanishedSubobjects == 0);
        CHECK(!opened.Value().readOnly);
        const ObjectHandle part = world->Resolve(lost, opened.Value().level);
        REQUIRE(!part.IsNull());
        CHECK(HasPayload<NativePayloadComponent>(*world, part, bytes));
    }

    AssetEnv env;
    ChangedTypes changed;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    EditorPackageSetConfig config;
    EditorPackageSetConfig changedConfig;
    AssetDatabaseLock lock;
    EntityRef lost;
    EntityRef kept;
    bool ready = false;
};

// 받은 행을 그대로 쿠킹하고 부른 수를 세는 쿠커다.
class CountingCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return writer.Error();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteU32(static_cast<uint32>(input.row->bytes.Size()));
        return writer.Error();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        ++calls;
        cookedType = input.row->type;
        return out.TryAppend(input.row->bytes);
    }

    mutable uint32 calls = 0;
    mutable TypeId cookedType{};
};

} // namespace

// 선언을 지운 클래스로 연 레벨은 읽기 전용도 dirty도 아니고, 저장하지 않으면 파일이 그대로라
// 클래스를 되돌렸을 때 값이 돌아온다. 저장하면 그 부분과 행이 파일에서 사라진다.
TEST(LevelVanishedSubobjects_OpenSaveReopen) {
    VanishedScene scene;
    REQUIRE(scene.ready && scene.SaveOriginal());
    Allocator& allocator = scene.env.allocator;
    {
        EditorPackageSet set(allocator, scene.changedConfig);
        UniquePtr<World> world = MakeWorld(allocator, scene.changed.types, 2);
        REQUIRE(set.Initialize() && world);
        auto opened = OpenLevel(allocator, set, *world, FixedId(VanishedLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().vanishedSubobjects == 1);
        CHECK(opened.Value().skippedObjects == 0);
        CHECK(opened.Value().failedComponentData == 0);
        CHECK(!opened.Value().readOnly);
        const EditorPackageInfo* info = set.Find(FixedId(VanishedLevelId));
        REQUIRE(info != nullptr);
        CHECK(!info->dirty && !info->readOnly);
        CHECK(world->Resolve(scene.lost, opened.Value().level).IsNull());
        const ObjectHandle kept = world->Resolve(scene.kept, opened.Value().level);
        REQUIRE(!kept.IsNull());
        CHECK(HasPayload<CookedPayloadComponent>(*world, kept, KeptBytes));

        // 검사 도구도 그 행을 맞지 않는 행으로 보지 않는다.
        Array<EntityRef> mismatched(allocator);
        uint32 unchecked = 0;
        REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(VanishedLevelId),
                                                 mismatched, unchecked, nullptr));
        CHECK(mismatched.IsEmpty() && unchecked == 0);
    }

    scene.CheckOriginal(3, LostBytes);
    {
        EditorPackageSet set(allocator, scene.changedConfig);
        UniquePtr<World> world = MakeWorld(allocator, scene.changed.types, 4);
        REQUIRE(set.Initialize() && world);
        auto opened = OpenLevel(allocator, set, *world, FixedId(VanishedLevelId));
        REQUIRE(opened);
        REQUIRE(SaveLevel(allocator, set, scene.lock, *world, opened.Value().level,
                          FixedId(VanishedLevelId)));
    }

    {
        EditorPackageSet set(allocator, scene.changedConfig);
        UniquePtr<World> world = MakeWorld(allocator, scene.changed.types, 5);
        REQUIRE(set.Initialize() && world);
        auto opened = OpenLevel(allocator, set, *world, FixedId(VanishedLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().vanishedSubobjects == 0);
        CHECK(!opened.Value().readOnly);
        const LevelAsset* asset =
            Pointer<LevelAsset>(set.Registry(), RepresentativeOf(set, VanishedLevelId));
        REQUIRE(asset != nullptr && asset->componentData.Size() == 1);
        CHECK(asset->componentData[0].type == ObjectTypeIdOf<CookedPayloadComponent>());
    }

    // 저장한 뒤에 클래스를 되돌리면 part는 새로 만든 상태다.
    scene.CheckOriginal(6, Span<const uint8>());
}

// 행이 사라진 부분의 수보다 많으면 남는 행은 맞지 않는 행 그대로다(읽기 전용).
TEST(LevelVanishedSubobjects_ExtraRowStillFails) {
    VanishedScene scene;
    REQUIRE(scene.ready && scene.SaveOriginal());
    Allocator& allocator = scene.env.allocator;
    EditorPackageSet set(allocator, scene.changedConfig);
    UniquePtr<World> world = MakeWorld(allocator, scene.changed.types, 2);
    REQUIRE(set.Initialize() && world);
    REQUIRE(set.Open(FixedId(VanishedLevelId)));
    {
        auto borrowed = set.Registry().ResolveForWrite<LevelAsset>(
            set.Access(), RepresentativeOf(set, VanishedLevelId));
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        // 남는 Component의 행을 사라진 타입의 행으로 바꾼다.
        for (LevelComponentData& row : pointer.Value()->componentData) {
            row.type = ObjectTypeIdOf<NativePayloadComponent>();
        }
    }

    auto opened = OpenLevel(allocator, set, *world, FixedId(VanishedLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().vanishedSubobjects == 1);
    CHECK(opened.Value().failedComponentData == 1);
    CHECK(opened.Value().readOnly);
}

// 저장하지 않고 쿠킹해도 사라진 부분의 행 때문에 멈추지 않고, 남는 행만 쿠킹한다.
TEST(LevelVanishedSubobjects_CookWithoutSaving) {
    VanishedScene scene;
    REQUIRE(scene.ready && scene.SaveOriginal());
    Allocator& allocator = scene.env.allocator;
    EditorPackageSet set(allocator, scene.changedConfig);
    REQUIRE(set.Initialize() && set.Open(FixedId(VanishedLevelId)));
    const EditorPackageInfo* info = set.Find(FixedId(VanishedLevelId));
    auto entry = scene.project.index.FindById(FixedId(VanishedLevelId));
    REQUIRE(info != nullptr && entry);

    CountingCooker cooker;
    LevelCookProcessor processor(allocator);
    REQUIRE(processor.AddComponentDataCooker(ObjectTypeIdOf<CookedPayloadComponent>(), cooker));
    REQUIRE(processor.AddComponentDataCooker(ObjectTypeIdOf<NativePayloadComponent>(), cooker));
    TargetProfile profile(allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    profile.bulkCodec = CookBulkCodec::None;
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    MemoryPackageSink sink(allocator);
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings(allocator);
    CookContext context;
    context.allocator = &allocator;
    context.registry = &set.Registry();
    context.access = set.Registry().OwnerAccess();
    context.package = info->package;
    context.entry = entry.Value();
    context.index = &scene.project.index;
    context.hooks = &scene.hooks;
    context.profile = &profile;
    context.cookerVersion = 1;
    context.bulkSource = info->store;
    context.sink = &sink;
    context.failure = &failure;
    context.dependencies = &opener;
    context.warnings = &warnings;
    REQUIRE(processor.Cook(context));
    CHECK(cooker.calls == 1);
    CHECK(cooker.cookedType == ObjectTypeIdOf<CookedPayloadComponent>());
    CHECK(failure.error == ErrorCode::None);
}

} // namespace level_vanished_subobject_edit_tests_file
