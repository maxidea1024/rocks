#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "RecordingLevelScriptBinder.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <Base/InitializerList.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Object/ClassRef.h>
#include <World/Component.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/LevelScriptFixture.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 본문 Sparks 클래스 연결 칸 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.7절 LP8a).
// 시험 binder를 LevelAsset hook 표 확장으로 걸면 쿠킹·복제 hook·데이터 버리기 검사가 임시
// Registry를 만든 직후 Bind하고 Shutdown 뒤(객체 0) Release한다. Bind 실패는 그 작업의 실패이고
// Release가 없다. binder가 없으면 부르지 않는다. 시험 키 공급은 레벨 cookKey에 Sparks 클래스 입력을
// 넣는다: 참인 형이 없으면 공급이 없을 때와 같은 키, 공급 byte가 바뀌면 다른 키, 공급 오류는 키
// 유도 실패다. Tryout 복사 묶기(LP8b1)는 TryoutLevelCopyTests.cpp, 실제 Sparks 클래스 끝단(LP8b2)은
// Sparks EI6f3b2 뒤다.
using namespace rocks;
using namespace rocks::editor_set_test;
using level_script_test::RecordingLevelScriptBinder;
using world_fixture::NativePayloadComponent;
using world_fixture::PlainLevelScript;
using world_fixture::SaveActor;

namespace level_script_hook_tests_file {

namespace {

constexpr uint64 ScriptLevelId = 5407;
constexpr uint64 ScriptCopyId = 5408;
// binder가 Bind에서 돌려줄 오류다.
constexpr ErrorCode BindError = ErrorCode::Busy;
// 키 공급이 돌려줄 오류다.
constexpr ErrorCode KeyError = ErrorCode::IoError;
constexpr uint8 Payload[] = {0x31, 0x32};

// target 형(기본 SaveActor)을 Sparks 클래스로 보는 시험 키 공급이다(salt를 쓴다). 그 형으로
// 불렸는지 기록한다.
class SaltKeySource final : public LevelScriptClassKeySource {
public:
    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override {
        ++calls;
        sawTarget = sawTarget || type == target;
        if (error != ErrorCode::None) {
            return Result<bool>::Failure(error);
        }

        // 거짓을 돌려주기 전에 byte를 써도 키에 들지 않아야 한다(형마다 새 writer).
        writer.WriteU32(salt);
        if (!scripted || type != target) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    Result<void> AppendClassAssets(TypeId type, Array<AssetId>& out) const noexcept override {
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        return type == target && asset != AssetId{} ? out.TryPushBack(asset)
                                                    : Result<void>::Success();
    }

    // target 클래스가 함수에서 쓰는 에셋이다(없으면 빈 id).
    AssetId asset{};
    uint32 salt = 1;
    bool scripted = true;
    TypeId target = GeneratedType<SaveActor>::Id();
    ErrorCode error = ErrorCode::None;
    mutable uint32 calls = 0;
    mutable bool sawTarget = false;
};

// 노드 형에 쿠커를 걸어 Bind 뒤 쿠킹이 실패하게 하는 시험 쿠커다(NativePayloadComponent에는 런타임
// hook ReadCookedLevelData가 없어 쿠킹이 Unsupported다 — 07-ComponentData.ko.md 7.4절 순서 3).
class UnusedComponentCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter&, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter&,
                                   const LevelComponentCookInput&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput&,
                               Array<uint8>&) const noexcept override {
        return Result<void>::Success();
    }
};

// 복제 hook 결과를 버리는 sink다(원본 패키지 저장소에서 읽는다).
class DiscardDuplicate final : public AssetDuplicateSink {
public:
    explicit DiscardDuplicate(PackageBulkSource& source) noexcept : source_(source) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return source_.ReadBulk(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef&, Array<uint8>&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Warn(AssetDiagnosticCode, uint64) noexcept override {
        return Result<void>::Success();
    }

private:
    PackageBulkSource& source_;
};

// 레벨 패키지 하나(SaveActor 하나 — native 편집 데이터 Component 하나)를 가진 에디터 집합이다.
struct ScriptHookScene {
    explicit ScriptHookScene(const char* tag) noexcept
        : root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          profile(env.allocator), hardDependencies(env.allocator) {
    }

    bool Start() noexcept {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) || !root.made ||
            !project.ready || !project.Rebuild()) {
            return false;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        if (!registered) {
            return false;
        }

        registration = Move(registered.Value());
        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0) ||
            !profile.id.TryAssign("Windows")) {
            return false;
        }

        set = Move(made.Value());
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/ScriptHooks");
        if (!path ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(), FixedId(ScriptLevelId)) ||
            !SaveShape()) {
            return false;
        }

        const EditorPackageInfo* info = set->Find(FixedId(ScriptLevelId));
        if (info == nullptr) {
            return false;
        }

        package = info->package;
        store = info->store;
        auto representative = set->Registry().FindChild(set->Access(), package, StringView());
        if (!representative) {
            return false;
        }

        asset = representative.Value();
        return true;
    }

    bool SaveShape() noexcept {
        WorldDesc desc;
        desc.name = "LevelScriptHooks";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c534843ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& world = *made.Value();
        auto opened = OpenLevel(env.allocator, *set, world, FixedId(ScriptLevelId));
        if (!opened) {
            return false;
        }

        SpawnParams params;
        params.level = opened.Value().level;
        auto holder = world.SpawnActorDeferred<SaveActor>(params);
        if (!holder) {
            return false;
        }

        auto component = world.AddComponent<NativePayloadComponent>(holder.Value());
        if (!component) {
            return false;
        }

        auto written = world.With<NativePayloadComponent>(
            component.Value(), [&](NativePayloadComponent& value) noexcept {
                return value.payload.TryAppend(Span<const uint8>(Payload, sizeof(Payload)));
            });
        if (withScript && !world.SetLevelScript(opened.Value().level,
                                                ClassRef<LevelScript>::Of<PlainLevelScript>())) {
            return false;
        }

        if (!(director == TypeId{}) &&
            !world.With<WorldSettings>(world.LevelWorldSettings(opened.Value().level),
                                       [this](WorldSettings& value) noexcept {
                                           value.directorOverride = ClassRef<Actor>(director);
                                       })) {
            return false;
        }

        return written.IsOk() && world.FinishSpawning(holder.Value()) &&
               SaveLevel(env.allocator, *set, lock, world, opened.Value().level,
                         FixedId(ScriptLevelId))
                   .IsOk();
    }

    // 시험 binder를 LevelAsset hook 표 확장으로 건다.
    bool Attach(const RecordingLevelScriptBinder& binder) noexcept {
        AssetTypeHooks extension;
        extension.extension = &binder;
        extension.extensionKind = LevelScriptRegistryBinderExtension;
        auto added = hooks.Register(GeneratedType<LevelAsset>::Id(), extension);
        if (!added) {
            return false;
        }

        binderRegistration = Move(added.Value());
        return FindLevelScriptRegistryBinder(&hooks) == &binder;
    }

    void Detach() noexcept {
        binderRegistration = AssetTypeHookRegistration();
    }

    Result<void> Cook(const LevelCookProcessor& processor) noexcept {
        auto entry = project.index.FindById(FixedId(ScriptLevelId));
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        MemoryPackageSink sink(env.allocator);
        MemoryPackageSink sidecar(env.allocator);
        hardDependencies.Clear();
        Array<CookDiagnostic> warnings(env.allocator);
        failure = AssetDiagnostic{};
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.package = package;
        context.entry = entry.Value();
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = store;
        context.sink = &sink;
        context.sidecar = &sidecar;
        context.failure = &failure;
        context.dependencies = &opener;
        context.warnings = &warnings;
        if (auto done = processor.Cook(context); !done) {
            return done;
        }

        auto contents = ReadPackage(env.allocator, sink.Bytes(), {});
        if (!contents) {
            return Result<void>::Failure(contents.Error());
        }

        for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
            if (dependency.kind != PackageDependencyKind::Hard) {
                continue;
            }

            if (auto pushed = hardDependencies.TryPushBack(dependency.asset); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Result<void> Duplicate() noexcept {
        ObjectRegistry& registry = set->Registry();
        auto type = registry.AcquireType(set->Access(), asset);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        DiscardDuplicate sink(*store);
        return hooks.PrepareDuplicate(registry, set->Access(), asset, type.Value().Id(),
                                      FixedId(ScriptCopyId), sink);
    }

    Result<void> CheckComponentData() noexcept {
        Array<EntityRef> mismatched(env.allocator);
        uint32 unchecked = 0;
        return FindMismatchedLevelComponentData(env.allocator, *set, FixedId(ScriptLevelId),
                                                mismatched, unchecked, &failure);
    }

    // 처리기의 cookKey 유도 입력 digest다.
    Result<ContentHash> DerivedKey(const LevelCookProcessor& processor) noexcept {
        auto entry = project.index.FindById(FixedId(ScriptLevelId));
        if (!entry) {
            return Result<ContentHash>::Failure(entry.Error());
        }

        NuggetKeyWriter writer;
        auto wrote = processor.WriteDerivedKey(writer, *entry.Value(), project.index);
        if (!wrote) {
            return Result<ContentHash>::Failure(wrote.Error());
        }

        return writer.Finish();
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    AssetTypeHookRegistration binderRegistration;
    TargetProfile profile;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    ObjectHandle package{};
    ObjectHandle asset{};
    PackageBulkSource* store = nullptr;
    AssetDiagnostic failure;
    // 마지막 성공한 Cook의 패키지가 상주시키는 에셋이다.
    Array<AssetId> hardDependencies;
    // 참이면 SaveShape가 레벨 스크립트(PlainLevelScript)를 둔다(Start 전에 정한다).
    bool withScript = false;
    // 0이 아니면 SaveShape가 WorldSettings의 GameDirector 클래스로 둔다(Start 전에 정한다).
    TypeId director{};
};

// 처리기를 장면의 TypeRegistry에 등록한다(WriteDerivedKey가 그 등록소를 쓴다).
struct ScriptHookCook {
    explicit ScriptHookCook(ScriptHookScene& scene) noexcept
        : processor(scene.env.allocator), table(scene.env.allocator, scene.env.types, fallback) {
        ready = RegisterLevelCookProcessor(&processor, table).IsOk();
    }

    LevelCookProcessor processor;
    DefaultCookProcessor fallback;
    CookProcessorTable table;
    bool ready = false;
};

} // namespace

// 쿠킹·복제 hook·데이터 버리기 검사는 임시 Registry를 만든 직후(객체 0) Bind하고 Shutdown 뒤
// (객체 0) 같은 Registry를 Release한다. binder가 없으면 부르지 않는다.
TEST(LevelScriptHooks_BindsTemporaryRegistries) {
    ScriptHookScene scene("level-script-hooks-bind");
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    REQUIRE(FindLevelScriptRegistryBinder(&scene.hooks) == nullptr);
    REQUIRE(FindLevelScriptRegistryBinder(nullptr) == nullptr);
    RecordingLevelScriptBinder binder;
    REQUIRE(scene.Attach(binder));

    REQUIRE(scene.Cook(cook.processor));
    CHECK(binder.binds == 1u && binder.releases == 1u);
    CHECK(binder.bindRegistry != &scene.set->Registry());

    REQUIRE(scene.Duplicate());
    CHECK(binder.binds == 2u && binder.releases == 2u);

    REQUIRE(scene.CheckComponentData());
    CHECK(binder.binds == 3u && binder.releases == 3u);
    CHECK(binder.bindLiveObjects == 0u && binder.releaseLiveObjects == 0u);
    CHECK(binder.releaseMatches && !binder.nested && !binder.bound);

    scene.Detach();
    REQUIRE(FindLevelScriptRegistryBinder(&scene.hooks) == nullptr);
    REQUIRE(scene.Cook(cook.processor));
    REQUIRE(scene.Duplicate());
    REQUIRE(scene.CheckComponentData());
    CHECK(binder.binds == 3u && binder.releases == 3u);
}

// Bind 실패는 그 작업의 실패(그 오류)이고 Release를 부르지 않는다.
TEST(LevelScriptHooks_BindFailureFailsTheWork) {
    ScriptHookScene scene("level-script-hooks-bind-failure");
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    RecordingLevelScriptBinder binder;
    binder.bindError = BindError;
    REQUIRE(scene.Attach(binder));

    CHECK(scene.Cook(cook.processor).Error() == BindError);
    CHECK(scene.failure.error == BindError);
    CHECK(scene.failure.code == AssetDiagnosticCode::None);
    CHECK(scene.Duplicate().Error() == BindError);
    CHECK(scene.CheckComponentData().Error() == BindError);
    CHECK(binder.binds == 3u && binder.releases == 0u);

    // 실패한 Bind는 묶음을 남기지 않는다 — 다음 작업은 다시 묶고 푼다.
    binder.bindError = ErrorCode::None;
    REQUIRE(scene.Cook(cook.processor));
    CHECK(binder.binds == 4u && binder.releases == 1u);
    CHECK(!binder.nested && !binder.bound);
}

// Bind가 성공한 뒤 작업이 실패해도(쿠커가 걸린 형에 런타임 hook이 없어 Unsupported) Shutdown 뒤
// 같은 Registry를 한 번 Release한다.
TEST(LevelScriptHooks_ReleasesAfterFailedWork) {
    ScriptHookScene scene("level-script-hooks-failed-work");
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    UnusedComponentCooker cooker;
    REQUIRE(
        cook.processor.AddComponentDataCooker(GeneratedType<NativePayloadComponent>::Id(), cooker));
    RecordingLevelScriptBinder binder;
    REQUIRE(scene.Attach(binder));

    CHECK(scene.Cook(cook.processor).Error() == ErrorCode::Unsupported);
    CHECK(binder.binds == 1u && binder.releases == 1u);
    CHECK(binder.releaseMatches && binder.releaseLiveObjects == 0u && !binder.bound);
}

// 키 공급: 공급이 없을 때와 참인 형이 없을 때는 같은 키, 참인 형이 있으면 다른 키, 공급 byte가
// 바뀌면 또 다른 키(같은 byte면 같은 키), 공급 오류는 키 유도 실패다.
TEST(LevelScriptHooks_ClassKeySourceEntersCookKey) {
    ScriptHookScene scene("level-script-hooks-key");
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    auto plain = scene.DerivedKey(cook.processor);
    REQUIRE(plain);

    SaltKeySource source;
    source.scripted = false;
    cook.processor.SetScriptClassKeySource(&source);
    auto none = scene.DerivedKey(cook.processor);
    REQUIRE(none);
    CHECK(none.Value() == plain.Value());
    CHECK(source.calls > 0u);
    // 거짓인 형이 쓴 byte는 버린다(salt가 달라도 같은 키).
    source.salt = 7;
    auto noneSalted = scene.DerivedKey(cook.processor);
    REQUIRE(noneSalted);
    CHECK(noneSalted.Value() == plain.Value());
    source.salt = 1;

    source.scripted = true;
    auto scripted = scene.DerivedKey(cook.processor);
    REQUIRE(scripted);
    CHECK(!(scripted.Value() == plain.Value()));
    auto again = scene.DerivedKey(cook.processor);
    REQUIRE(again);
    CHECK(again.Value() == scripted.Value());

    source.salt = 2;
    auto salted = scene.DerivedKey(cook.processor);
    REQUIRE(salted);
    CHECK(!(salted.Value() == scripted.Value()));

    source.error = KeyError;
    CHECK(scene.DerivedKey(cook.processor).Error() == KeyError);

    cook.processor.SetScriptClassKeySource(nullptr);
    auto detached = scene.DerivedKey(cook.processor);
    REQUIRE(detached);
    CHECK(detached.Value() == plain.Value());
}

// 본문 값이 고른 클래스(Docs/Design/SparksRelease.ko.md 4.1.1절): 노드로는 없고 WorldSettings의
// ClassRef 값만 가리키는 클래스도, 저장이 태그에 남겨 cookKey와 의존에 들고 쿠킹한 레벨이 그
// 클래스의 에셋을 Hard 의존으로 쥔다. 값을 두지 않은 레벨은 그 클래스를 묻지도 않는다.
TEST(LevelScriptHooks_PickedClassAssetsBecomeDependencies) {
    for (const bool picked : {false, true}) {
        ScriptHookScene scene(picked ? "level-script-hooks-picked" : "level-script-hooks-unpicked");
        scene.director = picked ? GeneratedType<PlainLevelScript>::Id() : TypeId{};
        REQUIRE(scene.Start());
        ScriptHookCook cook(scene);
        REQUIRE(cook.ready);
        auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Used");
        REQUIRE(path && NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                      path.Value(), FixedId(ScriptCopyId)));
        SaltKeySource source;
        source.asset = FixedId(ScriptCopyId);
        source.target = GeneratedType<PlainLevelScript>::Id();
        cook.processor.SetScriptClassKeySource(&source);
        REQUIRE(scene.DerivedKey(cook.processor));
        CHECK(source.sawTarget == picked);

        auto entry = scene.project.index.FindById(FixedId(ScriptLevelId));
        REQUIRE(entry);
        Array<AssetId> added(scene.env.allocator);
        REQUIRE(cook.processor.AppendCookDependencies(*entry.Value(), added));
        CHECK(added.Size() == (picked ? 1u : 0u));
        REQUIRE(scene.Cook(cook.processor));
        REQUIRE(scene.hardDependencies.Size() == (picked ? 1u : 0u));
        CHECK(!picked || scene.hardDependencies[0] == FixedId(ScriptCopyId));
        cook.processor.SetScriptClassKeySource(nullptr);
    }
}

// 본문에 든 클래스가 함수에서 쓰는 에셋(Docs/Design/SparksRelease.ko.md 4.1절): 레벨을 다시
// 저장하지 않아도 처리기가 쿠커에 의존으로 알리고, 쿠킹한 레벨의 Hard 의존이 된다. 공급이 없거나
// 본문에 없는 클래스면 없다. 공급의 오류는 둘 다 실패다.
TEST(LevelScriptHooks_ClassAssetsBecomeDependencies) {
    ScriptHookScene scene("level-script-hooks-assets");
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    // 같은 타입의 다른 레벨을 쓰이는 에셋으로 삼는다.
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Used");
    REQUIRE(path && NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types, path.Value(),
                                  FixedId(ScriptCopyId)));
    auto entry = scene.project.index.FindById(FixedId(ScriptLevelId));
    REQUIRE(entry);
    Array<AssetId> added(scene.env.allocator);
    REQUIRE(cook.processor.AppendCookDependencies(*entry.Value(), added));
    CHECK(added.IsEmpty());
    REQUIRE(scene.Cook(cook.processor));
    CHECK(scene.hardDependencies.IsEmpty());

    SaltKeySource source;
    source.asset = FixedId(ScriptCopyId);
    cook.processor.SetScriptClassKeySource(&source);
    REQUIRE(cook.processor.AppendCookDependencies(*entry.Value(), added));
    CHECK(added.Size() == 1 && added[0] == FixedId(ScriptCopyId));
    REQUIRE(scene.Cook(cook.processor));
    CHECK(scene.hardDependencies.Size() == 1 && scene.hardDependencies[0] == FixedId(ScriptCopyId));

    source.target = GeneratedType<PlainLevelScript>::Id();
    added.Clear();
    REQUIRE(cook.processor.AppendCookDependencies(*entry.Value(), added));
    CHECK(added.IsEmpty());
    REQUIRE(scene.Cook(cook.processor));
    CHECK(scene.hardDependencies.IsEmpty());

    source.error = KeyError;
    CHECK(cook.processor.AppendCookDependencies(*entry.Value(), added).Error() == KeyError);
    CHECK(scene.Cook(cook.processor).Error() == KeyError);
    cook.processor.SetScriptClassKeySource(nullptr);
}

// 레벨 스크립트 클래스도 키에 든다(Docs/Design/LevelScript 11.8절): 레벨 스크립트가 든 레벨이면 키
// 공급이 그 클래스로 불리고, 그 클래스에 참이면 키가 바뀐다.
TEST(LevelScriptHooks_LevelScriptClassEntersCookKey) {
    ScriptHookScene scene("level-script-hooks-script-key");
    scene.withScript = true;
    REQUIRE(scene.Start());
    ScriptHookCook cook(scene);
    REQUIRE(cook.ready);
    auto plain = scene.DerivedKey(cook.processor);
    REQUIRE(plain);

    SaltKeySource source;
    source.target = GeneratedType<PlainLevelScript>::Id();
    source.scripted = false;
    cook.processor.SetScriptClassKeySource(&source);
    auto none = scene.DerivedKey(cook.processor);
    REQUIRE(none);
    CHECK(none.Value() == plain.Value());
    CHECK(source.sawTarget);

    source.scripted = true;
    auto scripted = scene.DerivedKey(cook.processor);
    REQUIRE(scripted);
    CHECK(!(scripted.Value() == plain.Value()));
    cook.processor.SetScriptClassKeySource(nullptr);
}

} // namespace level_script_hook_tests_file
