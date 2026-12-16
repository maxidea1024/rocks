#include "EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetOperationRecord.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Core/Time/TimeSpan.h>
#include <Platform/File.h>
#include <Tags/TagDictionary.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집 레벨 세션 시험이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.6절 ST9a1): 열기·닫기
// (세대·관찰자·문서 표), 다른 레벨 열기, dirty 닫기 Busy·버리기, 저장, AssetPackageCloser, 실패
// 정리, Actor 부착 판정(CheckAttachActor·CheckDetachActor)과 저장 왕복, 에셋 세션
// CreateLevel(Create 단계 undo·redo), 편집 World subsystem catalog·설정 문맥(Docs/Design/
// RocksStrata 40.5절 6 — WS1), 편집 World 서비스(40.16절 4 — EW1)와 그 저장 전 함수(40.17절 1 —
// PS1).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_level_session_tests_file {

using namespace rocks::editor_session_test;
using editor::ActorAttachCheck;
using editor::AssetDeleteMode;
using editor::AssetOperationKind;
using editor::AssetOperationReport;
using editor::AttachParentActor;
using editor::CheckAttachActor;
using editor::CheckDetachActor;
using editor::CommandHeader;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::EditorLevelSessionListener;
using editor::EditorWorldEndHook;
using editor::EditorWorldService;
using editor::EditorWorldServices;
using editor::EditorWorldServiceToken;
using editor::TransactionClosingListener;
using editor::TransactionHistory;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

constexpr uint64 MainLevelId = 5701;
constexpr uint64 OtherLevelId = 5702;
constexpr uint64 PlainAssetId = 5703;
constexpr uint64 UnknownId = 5799;
constexpr StringView MainLevelPath = "/Game/Maps/Main";
constexpr StringView OtherLevelPath = "/Game/Maps/Other";
constexpr StringView PlainAssetPath = "/Game/Plain";
// 부착 왕복에서 Actor를 알아보는 점수다.
constexpr int32 ParentScore = 2;
constexpr int32 ChildScore = 1;
// 자동 저장 시험 주기(분)와 시작 시각(Unix 초 — 2026-12-11T00:00:00Z)이다.
constexpr uint32 LevelAutosaveMinutes = 1;
constexpr int64 LevelAutosaveStartUnixSeconds = 1796947200;
// 편집 World subsystem 시험의 catalog 제공자 이름과 형 이름이다(40.5절 6).
constexpr StringView EditorSubsystemOwner = "EditorLevelSessionTests";
constexpr const char* PlainSubsystemName = "EditorTestPlain";
constexpr const char* GameOnlySubsystemName = "EditorTestGameOnly";
constexpr const char* EditorOnlySubsystemName = "EditorTestEditorOnly";
constexpr const char* GameDependentSubsystemName = "EditorTestGameDependent";
// 세션 로그 머리말이다(EditorLevelSession.cpp의 Info).
constexpr StringView NoCatalogPrefix = "The editor World opens without module subsystems";
constexpr StringView SkippedPrefix = "The editor World skipped";
// 설정 문맥 Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId EditorSettingContext{0x45444C5653455400ull, 1};

// catalog로 올리는 시험 형이다: 판정 없음(기본 — 편집 World에 생긴다), 게임 전용, 편집 전용,
// 게임 전용에 필수 의존하는 것(MissingDependency로 생략).
class PlainEditorTestSubsystem final : public WorldSubsystem {};
class GameOnlyEditorTestSubsystem final : public WorldSubsystem {};
class EditorOnlyEditorTestSubsystem final : public WorldSubsystem {};
class GameDependentEditorTestSubsystem final : public WorldSubsystem {};

// 넷을 올린 catalog다(Add 순서 그대로 Collect된다). 소멸 때 offer를 뗀다(형 배열은 catalog보다
// 먼저 선언해 뗀 뒤에 부순다).
struct EditorSubsystemCatalog {
    explicit EditorSubsystemCatalog(Allocator& allocator) noexcept : catalog(allocator) {
        static const SubsystemKey needsGameOnly[] = {SubsystemKeyOf<GameOnlyEditorTestSubsystem>()};
        types[0] = MakeSubsystemType<WorldSubsystem, PlainEditorTestSubsystem>(PlainSubsystemName);
        types[1] = MakeSubsystemType<WorldSubsystem, GameOnlyEditorTestSubsystem>(
            GameOnlySubsystemName, {}, {}, &WorldSubsystemGameOnly);
        types[2] = MakeSubsystemType<WorldSubsystem, EditorOnlyEditorTestSubsystem>(
            EditorOnlySubsystemName, {}, {}, &WorldSubsystemEditorOnly);
        types[3] = MakeSubsystemType<WorldSubsystem, GameDependentEditorTestSubsystem>(
            GameDependentSubsystemName, Span<const SubsystemKey>(needsGameOnly));
        auto added = catalog.Add(EditorSubsystemOwner, Span<const WorldSubsystemType>(types));
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    ~EditorSubsystemCatalog() {
        if (ready) {
            catalog.Remove(token);
        }
    }

    WorldSubsystemType types[4];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    bool ready = false;
};

// 초기화한 설정 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct EditorSettingScene {
    EditorSettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, EditorSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~EditorSettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// 세션의 catalog 없음·생략 Info를 센다.
class SessionLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category != "EditorBackend" || event.level != LogLevel::Info) {
            return Result<void>::Success();
        }

        if (event.message.StartsWith(NoCatalogPrefix, StringComparison::CaseSensitive)) {
            ++noCatalog;
        } else if (event.message.StartsWith(SkippedPrefix, StringComparison::CaseSensitive)) {
            ++skipped;
        }

        return Result<void>::Success();
    }

    uint32 noCatalog = 0;
    uint32 skipped = 0;
};

// 세션 로그를 받는 수동 로그 시스템이다.
struct SessionLogs {
    SessionLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    SystemAllocator allocator;
    SessionLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 편집 World의 생략 목록이 시험 catalog 형 기대와 같은지다: 게임 전용 NotWanted, 넷째는 게임
// 전용 누락 MissingDependency(이 둘뿐 — 다른 생략 없음).
bool SkippedAsExpected(const World& world) noexcept {
    const Span<const SkippedSubsystem> skipped = world.SkippedSubsystems();
    if (skipped.Size() != 2) {
        return false;
    }

    const SkippedSubsystem& first = skipped[0];
    const SkippedSubsystem& second = skipped[1];
    return StringView(first.name) == GameOnlySubsystemName &&
           first.reason == SubsystemSkipReason::NotWanted &&
           StringView(second.name) == GameDependentSubsystemName &&
           second.reason == SubsystemSkipReason::MissingDependency &&
           StringView(second.missing) == GameOnlySubsystemName;
}

class CountingListener final : public EditorLevelSessionListener {
public:
    void OnLevelChanged(EditorLevelSession& session) noexcept override {
        ++calls;
        lastGeneration = session.Generation();
    }

    uint32 calls = 0;
    uint64 lastGeneration = 0;
};

// 레벨 세션 장면이다: 에셋 세션(디스크 임시 프로젝트, LevelAsset hook)에 저장한 레벨 둘(Main·
// Other)과 레벨 세션. 소멸: 레벨 세션 → 에셋 세션.
struct LevelScene {
    explicit LevelScene(AssetEnv& env) noexcept
        : allocator(env.allocator), base(env, "level-session-project", "level-session-engine") {
    }

    ~LevelScene() {
        if (levels != nullptr) {
            base.session.SetPackageCloser(nullptr);
        }

        levels.Reset();
    }

    bool Start(AssetEnv& env, const WorldSubsystemCatalog* catalog = nullptr,
               config::ConfigContext* settings = nullptr, OuterSubsystemLookup outerSubsystems = {},
               EditorWorldEndHook worldEnded = {}, const tags::TagDictionary* tags = nullptr,
               EditorWorldServices* worldServices = nullptr) noexcept {
        if (!RegisterWorldTypes(env.modules) || !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) ||
            !base.Prepare(env, nullptr) || !RegisterLevelAssetHooks(base.hooks) ||
            !base.Open(env) || !MakeLevel(env, MainLevelPath, MainLevelId) ||
            !MakeLevel(env, OtherLevelPath, OtherLevelId)) {
            return false;
        }

        EditorLevelSessionConfig config;
        config.assets = &base.session;
        config.types = &env.types;
        // 셸처럼 에셋 세션과 같은 이름 pool이다(40.5절 3).
        config.names = &env.names;
        config.subsystemCatalog = catalog;
        config.settings = settings;
        config.outerSubsystems = outerSubsystems;
        config.worldEnded = worldEnded;
        config.tags = tags;
        config.worldServices = worldServices;
        auto made = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, config);
        if (!made) {
            return false;
        }

        levels = Move(made.Value());
        return true;
    }

    // text에 빈 레벨을 만들어 저장하고 닫는다.
    bool MakeLevel(AssetEnv& env, StringView text, uint64 id) noexcept {
        auto path = ParseLogicalPath(allocator, text);
        auto scope = base.session.BeginWrite();
        return path && scope &&
               NewLevelAsset(allocator, base.session.Packages(), env.types, path.Value(),
                             FixedId(id)) &&
               base.session.Packages().Save(FixedId(id), scope.Value().Lock(),
                                            EditorSaveOptions{}) &&
               base.session.Packages().Close(FixedId(id));
    }

    CommandHeader Header() const noexcept {
        CommandHeader header;
        header.document = levels->Document()->Id();
        return header;
    }

    // 열린 레벨에 SaveActor를 Spawn한다(기록 — 레벨 패키지가 dirty가 된다).
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = levels->Level();
        auto spawned = levels->StructureCommands().SpawnActor(
            Header(), GeneratedType<SaveActor>::Id(), params);
        return spawned.IsSuccess() ? spawned.created : ObjectHandle{};
    }

    // actor에 루트 SaveComponent를 둔다(기록 없이 World 직접).
    ObjectHandle GiveRoot(ObjectHandle actor) noexcept {
        World& world = *levels->GetWorld();
        auto added = world.AddComponent<SaveComponent>(actor);
        if (!added) {
            return {};
        }

        auto set = world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        return set.IsOk() ? added.Value() : ObjectHandle{};
    }

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root = levels->GetWorld()->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool SetScore(ObjectHandle actor, int32 score) noexcept {
        auto set = levels->GetWorld()->With<SaveActor>(
            actor, [&](SaveActor& value) noexcept { value.score = score; });
        return set.IsOk();
    }

    // score인 Actor다(없으면 null).
    ObjectHandle FindByScore(int32 score) noexcept {
        World& world = *levels->GetWorld();
        ObjectHandle found;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto value =
                world.With<SaveActor>(actor, [](SaveActor& saved) noexcept { return saved.score; });
            if (value && value.Value() == score) {
                found = actor;
            }
        });
        return found;
    }

    bool SaveSettled() noexcept {
        World& world = *levels->GetWorld();
        if (!world.IsSettled() && !world.Settle()) {
            return false;
        }

        return static_cast<bool>(levels->Save());
    }

    const EditorPackageInfo* Info(uint64 id) noexcept {
        return base.session.Packages().Find(FixedId(id));
    }

    Allocator& allocator;
    SessionScene base;
    UniquePtr<EditorLevelSession> levels;
};

} // namespace

// 열기는 세대를 올리고 관찰자에게 알리며 문서를 표에 등록한다. 같은 레벨 다시 열기는 아무것도
// 하지 않고, 다른 레벨 열기는 앞 것을 닫고(집합에서도) 연다. 닫기는 문서 표를 비운다.
TEST(EditorLevelSession_OpensAndCloses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    CountingListener listener;
    REQUIRE(levels.AddListener(listener));
    CHECK(levels.AddListener(listener).Error() == ErrorCode::InvalidArgument);
    CHECK(!levels.IsOpen() && levels.Document() == nullptr && levels.GetWorld() == nullptr);
    CHECK(levels.Generation() == 0 && !levels.IsDirty());
    String path(scene.allocator);
    CHECK(!levels.LevelPath(path));
    // 열린 레벨이 없으면 저장은 NotReady, 닫기는 성공이다.
    CHECK(levels.Save().Error() == ErrorCode::NotReady);
    CHECK(levels.Close());
    CHECK(levels.Generation() == 0 && listener.calls == 0);

    AssetDiagnostic failure;
    REQUIRE(levels.Open(FixedId(MainLevelId), &failure));
    CHECK(levels.IsOpen() && levels.LevelId() == FixedId(MainLevelId));
    CHECK(levels.Generation() == 1 && listener.calls == 1 && listener.lastGeneration == 1);
    REQUIRE(levels.Document() != nullptr && levels.GetWorld() != nullptr);
    CHECK(!levels.Level().IsNull() && !levels.IsDirty() && !levels.IsReadOnly());
    CHECK(levels.Documents().Count() == 1);
    CHECK(levels.Documents().Find(levels.Document()->Id()) == levels.Document());
    CHECK(levels.OpenResult().actors == 0);
    CHECK(levels.LevelPath(path) && path.View() == MainLevelPath);

    // 같은 레벨은 그대로다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.Generation() == 1 && listener.calls == 1);

    // 다른 레벨: 앞 것을 닫고(세대 하나) 연다(세대 하나).
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(levels.LevelId() == FixedId(OtherLevelId) && levels.Generation() == 3);
    CHECK(listener.calls == 3 && levels.Documents().Count() == 1);
    CHECK(scene.Info(MainLevelId) == nullptr && scene.Info(OtherLevelId) != nullptr);
    CHECK(levels.LevelPath(path) && path.View() == OtherLevelPath);

    REQUIRE(levels.Close());
    CHECK(!levels.IsOpen() && levels.Generation() == 4 && listener.calls == 4);
    CHECK(levels.Documents().Count() == 0 && levels.Document() == nullptr);
    CHECK(scene.Info(OtherLevelId) == nullptr);

    // 관찰자를 떼면 더 불리지 않는다.
    levels.RemoveListener(listener);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(listener.calls == 4 && levels.Generation() == 5);
}

// 편집이 레벨 패키지를 dirty로 둔다. dirty면 다른 레벨 열기·닫기가 Busy이고 열린 레벨은 그대로다.
// 저장하면 깨끗하고(저장 수가 오른다) 버리고 닫으면 편집이 사라진다(다시 열면 저장한 상태).
TEST(EditorLevelSession_DirtyCloseAndSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(levels.IsDirty());
    CHECK(levels.Open(FixedId(OtherLevelId)).Error() == ErrorCode::Busy);
    CHECK(levels.Close().Error() == ErrorCode::Busy);
    CHECK(levels.IsOpen() && levels.LevelId() == FixedId(MainLevelId));
    CHECK(levels.Generation() == 1);

    const uint64 savesBefore = scene.Info(MainLevelId)->saves;
    REQUIRE(scene.SaveSettled());
    CHECK(!levels.IsDirty() && scene.Info(MainLevelId)->saves == savesBefore + 1);

    // 저장하지 않은 둘째 Actor는 버리고 닫으면 사라진다.
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(levels.IsDirty());
    REQUIRE(levels.Close(true));
    CHECK(!levels.IsOpen() && scene.Info(MainLevelId) == nullptr);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.OpenResult().actors == 1 && !levels.IsDirty());
}

// AssetPackageCloser: 열린 레벨이 dirty면 버리기 아닌 닫기는 Busy(열린 채), 버리기면 레벨을
// 닫는다(세대). 다른 열린 패키지는 집합에서 닫고 열리지 않은 id는 성공이다. 에셋 세션 삭제가
// closer로 열린 레벨을 닫는다.
TEST(EditorLevelSession_ClosesPackagesForAssetSession) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(levels.ClosePackage(FixedId(MainLevelId), false).Error() == ErrorCode::Busy);
    CHECK(levels.IsOpen() && levels.Generation() == 1);
    REQUIRE(levels.ClosePackage(FixedId(MainLevelId), true));
    CHECK(!levels.IsOpen() && levels.Generation() == 2 && scene.Info(MainLevelId) == nullptr);

    // 다른 패키지: 집합에서 닫는다. 열리지 않은 id는 할 일이 없다.
    REQUIRE(scene.base.session.Packages().Open(FixedId(OtherLevelId)));
    REQUIRE(levels.ClosePackage(FixedId(OtherLevelId), false));
    CHECK(scene.Info(OtherLevelId) == nullptr && levels.Generation() == 2);
    CHECK(levels.ClosePackage(FixedId(UnknownId), false));

    // 에셋 세션 삭제가 열린(깨끗한) 레벨을 닫고 휴지통에 넣는다.
    scene.base.session.SetPackageCloser(&levels);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    AssetOperationReport report(scene.allocator);
    REQUIRE(scene.base.session.Delete(MainLevelPath, AssetDeleteMode::Normal, report));
    CHECK(!levels.IsOpen() && scene.Info(MainLevelId) == nullptr);
    CHECK(scene.base.Entry(MainLevelPath) == nullptr);
}

// 실패한 열기는 열린 레벨 없이 남고(세대·관찰자 그대로) 이 호출이 연 패키지를 닫는다: 없는 id,
// 레벨이 아닌 에셋(TypeMismatch). 설정이 빠진 세션은 NotReady다.
TEST(EditorLevelSession_OpenFailuresCleanUp) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(scene.base.session.Packages().Close(FixedId(PlainAssetId)));

    AssetDiagnostic failure;
    CHECK(!levels.Open(FixedId(UnknownId), &failure));
    CHECK(!levels.IsOpen() && levels.Generation() == 0 && levels.Documents().Count() == 0);
    CHECK(levels.Open(FixedId(PlainAssetId), &failure).Error() == ErrorCode::TypeMismatch);
    CHECK(!levels.IsOpen() && levels.Generation() == 0);
    CHECK(scene.Info(PlainAssetId) == nullptr);

    // 실패 뒤에도 정상 열기가 된다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.Generation() == 1);

    EditorLevelSessionConfig empty;
    EditorLevelSession unset(scene.allocator, empty);
    CHECK(unset.Open(FixedId(MainLevelId)).Error() == ErrorCode::NotReady);
}

// 부착 판정: 같은 Actor Self, 루트 없음 NoRootComponent, Actor 아님 NotActor, 붙지 않은 떼기
// NotAttached, 붙인 뒤 같은 부모 AlreadyAttached·거꾸로 Descendant·떼기 Allowed. 부착은 저장
// 왕복한다(다시 연 World의 부모 Actor).
TEST(EditorLevelSession_AttachChecksAndRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    World& world = *levels.GetWorld();
    const ObjectHandle parent = scene.Spawn();
    const ObjectHandle child = scene.Spawn();
    const ObjectHandle bare = scene.Spawn();
    REQUIRE(!parent.IsNull() && !child.IsNull() && !bare.IsNull());
    const ObjectHandle parentRoot = scene.GiveRoot(parent);
    const ObjectHandle childRoot = scene.GiveRoot(child);
    REQUIRE(!parentRoot.IsNull() && !childRoot.IsNull());
    REQUIRE(scene.SetScore(parent, ParentScore) && scene.SetScore(child, ChildScore));

    CHECK(CheckAttachActor(world, child, child) == ActorAttachCheck::Self);
    CHECK(CheckAttachActor(world, child, bare) == ActorAttachCheck::NoRootComponent);
    CHECK(CheckAttachActor(world, bare, parent) == ActorAttachCheck::NoRootComponent);
    CHECK(CheckAttachActor(world, child, ObjectHandle{}) == ActorAttachCheck::NotActor);
    CHECK(CheckAttachActor(world, child, levels.Level()) == ActorAttachCheck::NotActor);
    CHECK(CheckAttachActor(world, child, parentRoot) == ActorAttachCheck::NotActor);
    CHECK(CheckAttachActor(world, child, parent) == ActorAttachCheck::Allowed);
    CHECK(CheckDetachActor(world, child) == ActorAttachCheck::NotAttached);
    CHECK(CheckDetachActor(world, bare) == ActorAttachCheck::NoRootComponent);
    CHECK(CheckDetachActor(world, ObjectHandle{}) == ActorAttachCheck::NotActor);
    CHECK(AttachParentActor(world, child).IsNull());

    auto attached = levels.StructureCommands().Attach(scene.Header(), childRoot, parentRoot);
    REQUIRE(attached.IsSuccess());
    CHECK(AttachParentActor(world, child) == parent);
    CHECK(CheckAttachActor(world, child, parent) == ActorAttachCheck::AlreadyAttached);
    CHECK(CheckAttachActor(world, parent, child) == ActorAttachCheck::Descendant);
    CHECK(CheckDetachActor(world, child) == ActorAttachCheck::Allowed);

    // 저장하고 닫았다 다시 열면 같은 부착이다.
    REQUIRE(scene.SaveSettled());
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.OpenResult().actors == 3);
    const ObjectHandle reopenedParent = scene.FindByScore(ParentScore);
    const ObjectHandle reopenedChild = scene.FindByScore(ChildScore);
    REQUIRE(!reopenedParent.IsNull() && !reopenedChild.IsNull());
    CHECK(AttachParentActor(*levels.GetWorld(), reopenedChild) == reopenedParent);
    CHECK(AttachParentActor(*levels.GetWorld(), reopenedParent).IsNull());

    // Static 루트는 Static 부모에만 붙는다(UE CanParentActors). 거꾸로(움직이는 자식 → Static
    // 부모)는 된다.
    World& reopened = *levels.GetWorld();
    const ObjectHandle fixed = scene.Spawn();
    REQUIRE(!fixed.IsNull());
    const ObjectHandle fixedRoot = scene.GiveRoot(fixed);
    REQUIRE(!fixedRoot.IsNull());
    REQUIRE(reopened.With<SceneComponent>(fixedRoot, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    CHECK(CheckAttachActor(reopened, fixed, reopenedParent) == ActorAttachCheck::MobilityMismatch);
    CHECK(CheckAttachActor(reopened, reopenedChild, fixed) == ActorAttachCheck::Allowed);
}

// 자동 저장 연결이다(Docs/Design/RocksStrata 32장 개정 2): 연 레벨 문서의 참여자가 걸려 dirty
// 레벨의 사본을 쓰고, 저장·버리고 닫기 뒤 항목이 바로 지워지며, 닫은 뒤 Tick은 부서진 문서를 부르지
// 않는다. SetAutosave(nullptr)가 열린 문서의 참여자를 뗀다(다시 걸 수 있다).
TEST(EditorLevelSession_AutosaveParticipant) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = LevelAutosaveMinutes;
    editor::AutosaveService autosave(scene.allocator, scene.base.session.Packages(),
                                     platform::PhysicalFileSystem(), scene.base.session.Layout(),
                                     settings);
    const DateTime start = DateTime::TryFromUnixSeconds(LevelAutosaveStartUnixSeconds).Value();
    auto at = [&](int64 periods) noexcept {
        return start +
               TimeSpan::FromTicks(periods * LevelAutosaveMinutes *
                                   editor::AutosaveSecondsPerMinute * TimeSpan::TicksPerSecond);
    };

    REQUIRE(autosave.Start(at(0)));
    REQUIRE(levels.SetAutosave(&autosave));
    CHECK(levels.Autosave() == &autosave);

    // 연 레벨의 참여자가 걸렸다(두 번 걸기는 InvalidArgument) — dirty 레벨 사본을 쓴다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(autosave.AddParticipant(levels.Document()->Autosave()).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(!scene.Spawn().IsNull());
    auto first = autosave.Tick(at(1));
    REQUIRE(first);
    CHECK(first.Value().state == editor::AutosaveTickState::Ran && first.Value().written == 1);
    CHECK(autosave.FindEntry(FixedId(MainLevelId)) != nullptr);

    // 저장 뒤 항목이 바로 지워진다.
    REQUIRE(scene.SaveSettled());
    CHECK(autosave.FindEntry(FixedId(MainLevelId)) == nullptr);

    // 버리고 닫은 뒤에도 지워지고, 닫힌 문서는 다음 Tick이 부르지 않는다.
    REQUIRE(!scene.Spawn().IsNull());
    auto second = autosave.Tick(at(2));
    REQUIRE(second);
    CHECK(second.Value().written == 1 && autosave.FindEntry(FixedId(MainLevelId)) != nullptr);
    REQUIRE(levels.Close(true));
    CHECK(autosave.FindEntry(FixedId(MainLevelId)) == nullptr);
    auto third = autosave.Tick(at(3));
    REQUIRE(third);
    CHECK(third.Value().state == editor::AutosaveTickState::Ran && third.Value().written == 0 &&
          third.Value().failed == 0);

    // 떼면 열린 문서의 참여자도 떨어진다(다시 걸 수 있다).
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.SetAutosave(nullptr));
    CHECK(levels.Autosave() == nullptr);
    REQUIRE(autosave.AddParticipant(levels.Document()->Autosave()));
    autosave.RemoveParticipant(levels.Document()->Autosave());
    REQUIRE(autosave.Shutdown(true));
}

// CreateLevel: 빈 경로면 그 이름, 차 있으면 복제 이름 규칙의 다음 이름으로 새 레벨을 저장하고
// 닫는다(Create 단계 — before = after). undo는 휴지통, redo는 되살림이다. 열린 dirty 레벨의 undo는
// closer가 거부한다(Busy — 레벨은 열린 채). `/Game` 밖은 InvalidArgument다.
TEST(EditorAssetSession_CreateLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorAssetSession& session = scene.base.session;
    EditorLevelSession& levels = *scene.levels;
    AssetOperationReport report(scene.allocator);

    REQUIRE(session.CreateLevel("/Game/Maps/NewLevel", report));
    CHECK(report.path.View() == "/Game/Maps/NewLevel" && !report.id.IsNull());
    CHECK(report.recorded && session.Packages().Find(report.id) == nullptr);
    CHECK(scene.base.Entry("/Game/Maps/NewLevel") != nullptr);
    const AssetId first = report.id;

    REQUIRE(session.CreateLevel("/Game/Maps/NewLevel", report));
    CHECK(report.path.View() == "/Game/Maps/NewLevel1" && report.id != first);
    const AssetId second = report.id;
    const auto* top = session.History().PeekUndo();
    REQUIRE(top != nullptr && top->steps.Size() == 1);
    CHECK(top->steps[0].kind == AssetOperationKind::Create && top->steps[0].id == second);
    CHECK(top->steps[0].before.View() == "/Game/Maps/NewLevel1" &&
          top->steps[0].after.View() == "/Game/Maps/NewLevel1");

    // 만든 레벨은 레벨 세션이 연다.
    REQUIRE(levels.Open(second));
    CHECK(levels.OpenResult().actors == 0);

    // 열린 dirty 레벨의 undo는 closer가 거부한다.
    session.SetPackageCloser(&levels);
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(session.Undo(report).Error() == ErrorCode::Busy);
    CHECK(levels.IsOpen() && levels.LevelId() == second);

    // 버리고 닫은 뒤 undo는 휴지통, redo는 되살린다.
    REQUIRE(levels.Close(true));
    REQUIRE(session.Undo(report));
    CHECK(scene.base.Entry("/Game/Maps/NewLevel1") == nullptr);
    REQUIRE(session.Redo(report));
    CHECK(scene.base.Entry("/Game/Maps/NewLevel1") != nullptr);
    REQUIRE(levels.Open(second));

    CHECK(session.CreateLevel("/Engine/NewLevel", report).Error() == ErrorCode::InvalidArgument);
    CHECK(!session.CreateLevel("/Game/Bad Name?", report));
}

// 40.5절 6(WS1 — STD219·STD221): catalog를 주면 편집 World가 판정 없음·편집 전용 형을 만들고
// 게임 전용은 NotWanted, 그것에 필수 의존하는 형은 MissingDependency로 생략한다(Info 한 줄).
// 설정 문맥을 주면 World::Settings()가 그것이고, 객체 Registry 이름 pool은 설정의 names다. 다른
// 레벨로 다시 열어도(배열 재사용) 같은 목록이고, 닫으면 World가 없다.
TEST(EditorLevelSession_SubsystemCatalogAndSettings) {
    EditorSettingScene settings;
    SessionLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    AssetEnv env;
    REQUIRE(env.Ready());
    EditorSubsystemCatalog catalog(env.allocator);
    REQUIRE(catalog.ready);
    LevelScene scene(env);
    REQUIRE(scene.Start(env, &catalog.catalog, settings.config.Get()));
    EditorLevelSession& levels = *scene.levels;

    const uint64 levelIds[] = {MainLevelId, OtherLevelId};
    for (const uint64 id : levelIds) {
        REQUIRE(levels.Open(FixedId(id)));
        World& world = *levels.GetWorld();
        CHECK(world.Kind() == WorldKind::Editor);
        CHECK(world.GetSubsystem<PlainEditorTestSubsystem>() != nullptr);
        CHECK(world.GetSubsystem<EditorOnlyEditorTestSubsystem>() != nullptr);
        CHECK(world.GetSubsystem<GameOnlyEditorTestSubsystem>() == nullptr);
        CHECK(world.GetSubsystem<GameDependentEditorTestSubsystem>() == nullptr);
        CHECK(SkippedAsExpected(world));
        CHECK(world.Settings() == settings.config.Get());
        CHECK(world.Objects().Names() == &env.names);
    }

    logs.Pump();
    CHECK(logs.sink.skipped == 2);
    CHECK(logs.sink.noCatalog == 0);
    REQUIRE(levels.Close());
    CHECK(levels.GetWorld() == nullptr);
}

// 40.5절 3: catalog가 없으면 subsystem 없이 열고(설정도 없으면 Settings() null) 세션마다 처음 한
// 번만 Info를 남긴다.
TEST(EditorLevelSession_NoCatalogOpensWithoutSubsystems) {
    SessionLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;

    const uint64 levelIds[] = {MainLevelId, OtherLevelId};
    for (const uint64 id : levelIds) {
        REQUIRE(levels.Open(FixedId(id)));
        World& world = *levels.GetWorld();
        CHECK(world.GetSubsystem<PlainEditorTestSubsystem>() == nullptr);
        CHECK(world.SkippedSubsystems().Size() == 0);
        CHECK(world.Settings() == nullptr);
        // 바깥 창이 없으면 바깥 조회는 언제나 nullptr다(40.10절 1).
        CHECK(world.FindOuterSubsystem(SubsystemKeyOf<LevelScene>()) == nullptr);
    }

    logs.Pump();
    CHECK(logs.sink.noCatalog == 1);
    CHECK(logs.sink.skipped == 0);
}

namespace {

constexpr const char* OuterReadingSubsystemName = "EditorTestOuterReading";
constexpr const char* FailingSubsystemName = "EditorTestFailing";

// 바깥 subsystem 창 시험의 표다(키 하나 — 셸 표 ShellOuterSubsystems 대신).
struct OuterProbe {
    int* subsystem = nullptr;
};

void* FindOuterProbe(const void* context, SubsystemKey key) noexcept {
    const auto& probe = *static_cast<const OuterProbe*>(context);
    return key == SubsystemKeyOf<OuterProbe>() ? probe.subsystem : nullptr;
}

// Initialize에서 바깥 창을 읽어 둔다(40.10절 3 — 첫 레벨 열기 전에 넣은 것을 subsystem Initialize가
// 본다).
class OuterReadingEditorTestSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World& world) noexcept override {
        seen = world.FindOuterSubsystem(SubsystemKeyOf<OuterProbe>());
        return Result<void>::Success();
    }

    void* seen = nullptr;
};

// Initialize가 언제나 실패한다(편집 World Initialize 실패 — 40.10절 5).
class FailingEditorTestSubsystem final : public WorldSubsystem {
public:
    Result<void> Initialize(World&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

// 형 하나를 올린 catalog다(소멸 때 offer를 뗀다).
struct SingleSubsystemCatalog {
    SingleSubsystemCatalog(Allocator& allocator, const WorldSubsystemType& type) noexcept
        : catalog(allocator) {
        types[0] = type;
        auto added = catalog.Add(EditorSubsystemOwner, Span<const WorldSubsystemType>(types));
        ready = added.IsOk();
        if (ready) {
            token = added.Value();
        }
    }

    ~SingleSubsystemCatalog() {
        if (ready) {
            catalog.Remove(token);
        }
    }

    WorldSubsystemType types[1];
    WorldSubsystemCatalog catalog;
    SubsystemCatalogToken token{};
    bool ready = false;
};

} // namespace

// 40.10절 1·3(OS1): 세션 설정의 바깥 창이 편집 World의 FindOuterSubsystem에 그대로 쓰인다(다른
// 레벨로 다시 열어도 같고, World subsystem Initialize도 본다). 없는 키는 nullptr다(창 없는 세션은
// NoCatalog 시험이 본다).
TEST(EditorLevelSession_OuterSubsystemsReachTheWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SingleSubsystemCatalog catalog(
        env.allocator, MakeSubsystemType<WorldSubsystem, OuterReadingEditorTestSubsystem>(
                           OuterReadingSubsystemName));
    REQUIRE(catalog.ready);
    int subsystem = 0;
    const OuterProbe probe{&subsystem};
    LevelScene scene(env);
    REQUIRE(
        scene.Start(env, &catalog.catalog, nullptr, OuterSubsystemLookup{&FindOuterProbe, &probe}));
    EditorLevelSession& levels = *scene.levels;
    const uint64 levelIds[] = {MainLevelId, OtherLevelId};
    for (const uint64 id : levelIds) {
        REQUIRE(levels.Open(FixedId(id)));
        World& world = *levels.GetWorld();
        CHECK(world.FindOuterSubsystem(SubsystemKeyOf<OuterProbe>()) == &subsystem);
        CHECK(world.FindOuterSubsystem(SubsystemKeyOf<LevelScene>()) == nullptr);
        const auto* reading = world.GetSubsystem<OuterReadingEditorTestSubsystem>();
        REQUIRE(reading != nullptr);
        CHECK(reading->seen == &subsystem);
    }

    REQUIRE(levels.Close());
}

// 편집 World 태그 사전(Docs/Design/RocksStrata 40.12절 SN1b): 준 사전이 열 때마다(다른 레벨로
// 바꿔 열어도) World::Tags()이고, 주지 않으면 사전 없는 World다.
TEST(EditorLevelSession_TagDictionaryReachesTheWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        tags::TagDictionary dictionary(env.allocator);
        LevelScene scene(env);
        REQUIRE(scene.Start(env, nullptr, nullptr, {}, {}, &dictionary));
        EditorLevelSession& levels = *scene.levels;
        const uint64 levelIds[] = {MainLevelId, OtherLevelId};
        for (const uint64 id : levelIds) {
            REQUIRE(levels.Open(FixedId(id)));
            CHECK(levels.GetWorld()->Tags() == &dictionary);
        }

        REQUIRE(levels.Close());
    }

    AssetEnv bare;
    REQUIRE(bare.Ready());
    LevelScene scene(bare);
    REQUIRE(scene.Start(bare));
    REQUIRE(scene.levels->Open(FixedId(MainLevelId)));
    CHECK(scene.levels->GetWorld()->Tags() == nullptr);
    REQUIRE(scene.levels->Close());
}

namespace {

constexpr usize MaxRecordedWorldEnds = 8;

// 끝 hook 시험의 기록이다(받은 횟수·마지막 World, 호출마다 그때 World 상태).
struct WorldEndRecord {
    usize calls = 0;
    const World* last = nullptr;
    WorldState states[MaxRecordedWorldEnds] = {};

    // 받은 호출마다 World가 정리를 마친 상태였는지다.
    bool AllDestroyed() const noexcept {
        for (usize at = 0; at < calls && at < MaxRecordedWorldEnds; ++at) {
            if (states[at] != WorldState::Destroyed) {
                return false;
            }
        }

        return calls <= MaxRecordedWorldEnds;
    }
};

void RecordWorldEnd(void* context, World& world) noexcept {
    auto& record = *static_cast<WorldEndRecord*>(context);
    if (record.calls < MaxRecordedWorldEnds) {
        record.states[record.calls] = world.State();
    }

    ++record.calls;
    record.last = &world;
}

} // namespace

// 40.10절 5·6(Sparks f3-D3): 세션이 편집 World를 놓는 길마다 Shutdown 뒤 World마다 한 번 끝 hook이
// 온다 — 다른 레벨 열기 앞의 닫기, Close, ClosePackage, 열기 실패 정리, 세션 소멸. hook 없는 세션은
// 다른 시험이 모두 본다.
TEST(EditorLevelSession_WorldEndHookPerReleasedWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WorldEndRecord record;
    LevelScene scene(env);
    REQUIRE(scene.Start(env, nullptr, nullptr, {}, EditorWorldEndHook{&RecordWorldEnd, &record}));
    EditorLevelSession& levels = *scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(record.calls == 0);
    const World* first = levels.GetWorld();
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(record.calls == 1 && record.last == first);

    const World* second = levels.GetWorld();
    REQUIRE(levels.Close());
    CHECK(record.calls == 2 && record.last == second);
    // 열린 World가 없으면 다시 닫아도 hook이 없다.
    REQUIRE(levels.Close());
    CHECK(record.calls == 2);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    const World* third = levels.GetWorld();
    REQUIRE(levels.ClosePackage(FixedId(MainLevelId), false));
    CHECK(record.calls == 3 && record.last == third && !levels.IsOpen());

    // 열기 실패: World는 만들고 Initialize한 뒤 레벨 읽기에서 실패했다 — 그 World에도 온다.
    AssetDiagnostic failure;
    CHECK(!levels.Open(FixedId(UnknownId), &failure));
    CHECK(record.calls == 4 && levels.GetWorld() == nullptr);

    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    const World* last = levels.GetWorld();
    scene.base.session.SetPackageCloser(nullptr);
    scene.levels.Reset();
    CHECK(record.calls == 5 && record.last == last);
    CHECK(record.AllDestroyed());
}

// 40.10절 5(Sparks f3-D3): World Initialize가 실패한 열기도 그 World(Created에서 Shutdown)에 끝
// hook을 한 번 준다 — Engine CreateWorld 실패 정리와 같다. 세션은 닫힌 채 남는다.
TEST(EditorLevelSession_WorldEndHookAfterInitializeFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SingleSubsystemCatalog catalog(
        env.allocator,
        MakeSubsystemType<WorldSubsystem, FailingEditorTestSubsystem>(FailingSubsystemName));
    REQUIRE(catalog.ready);
    WorldEndRecord record;
    LevelScene scene(env);
    REQUIRE(scene.Start(env, &catalog.catalog, nullptr, {},
                        EditorWorldEndHook{&RecordWorldEnd, &record}));
    EditorLevelSession& levels = *scene.levels;

    CHECK(levels.Open(FixedId(MainLevelId)).Error() == ErrorCode::Unsupported);
    CHECK(record.calls == 1 && record.last != nullptr && record.AllDestroyed());
    CHECK(!levels.IsOpen() && levels.GetWorld() == nullptr && levels.Generation() == 0);
}

namespace {

constexpr usize MaxServiceEvents = 32;
// 서비스 시험의 실패 오류다(started가 돌려준다).
constexpr ErrorCode ServiceStartError = ErrorCode::Unsupported;
// 서비스 시작 실패 Error 로그의 머리말이다(EditorWorldServices.cpp).
constexpr StringView ServiceStartFailedPrefix = "The editor World service 'Second' could not start";
// 편집 World 끝 hook 기록의 표지다(서비스 +id·-id와 겹치지 않는다).
constexpr int32 WorldEndedEvent = 1000;

// 서비스 시험의 기록이다: 시작은 +id, 끝은 -id 순서로 쌓는다. ended가 올 때 문서·기록부·World가
// 살아 있었는지도 본다.
struct ServiceLog {
    void Push(int32 event) noexcept {
        if (count < MaxServiceEvents) {
            events[count] = event;
        }

        ++count;
    }

    // 기록이 expected와 같은지다.
    bool Is(std::initializer_list<int32> expected) const noexcept {
        if (count != expected.size()) {
            return false;
        }

        usize at = 0;
        for (int32 event : expected) {
            if (events[at++] != event) {
                return false;
            }
        }

        return true;
    }

    void Clear() noexcept {
        count = 0;
    }

    int32 events[MaxServiceEvents] = {};
    usize count = 0;
    EditorLevelSession* levels = nullptr;
    EditorWorldServices* services = nullptr;
    // ended마다 문서·기록부·World가 살아 있었는지다(하나라도 아니면 거짓).
    bool endedWhileAlive = true;
};

// 서비스가 기록부에 다는 닫기 직전 구독이다(지형 병합 처리기 자리 — 불린 수를 센다).
class ServiceClosingCounter final : public TransactionClosingListener {
public:
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override {
        (void)history;
        (void)id;
        ++calls;
    }

    uint32 calls = 0;
};

// 서비스 하나다(context).
struct ServiceProbe {
    ServiceLog* log = nullptr;
    int32 id = 0;
    bool fail = false;
    // 있으면 started 안에서 Add해 본다(Busy여야 한다).
    const EditorWorldService* addInside = nullptr;
    ErrorCode insideAdd = ErrorCode::None;
    World* world = nullptr;
    TransactionHistory* history = nullptr;
    // 참이면 started에서 기록부에 closing을 달고 ended에서 뗀다.
    bool listen = false;
    bool listening = false;
    ServiceClosingCounter closing{};
    // 있으면 ended 안에서 Add해 본다(Busy여야 한다).
    const EditorWorldService* addInsideEnded = nullptr;
    ErrorCode endedAdd = ErrorCode::None;
};

Result<void> ProbeStarted(void* context, World& world, TransactionHistory& history) noexcept {
    auto& probe = *static_cast<ServiceProbe*>(context);
    probe.log->Push(probe.id);
    probe.world = &world;
    probe.history = &history;
    if (probe.addInside != nullptr) {
        auto added = probe.log->services->Add(*probe.addInside);
        probe.insideAdd = added ? ErrorCode::None : added.Error();
    }

    if (probe.listen) {
        if (auto listened = history.AddClosingListener(probe.closing); !listened) {
            return listened;
        }

        probe.listening = true;
    }

    return probe.fail ? Result<void>::Failure(ServiceStartError) : Result<void>::Success();
}

void ProbeEnded(void* context, World& world) noexcept {
    auto& probe = *static_cast<ServiceProbe*>(context);
    ServiceLog& log = *probe.log;
    log.Push(-probe.id);
    const bool alive = log.levels != nullptr && log.levels->Document() != nullptr &&
                       log.levels->GetWorld() == &world && probe.world == &world &&
                       &log.levels->Document()->History() == probe.history &&
                       world.State() == WorldState::Initialized;
    log.endedWhileAlive = log.endedWhileAlive && alive;
    if (probe.listening) {
        probe.history->RemoveClosingListener(probe.closing);
        probe.listening = false;
    }

    if (probe.addInsideEnded != nullptr) {
        auto added = log.services->Add(*probe.addInsideEnded);
        probe.endedAdd = added ? ErrorCode::None : added.Error();
    }
}

// 편집 World 끝 hook이 기록에 WorldEndedEvent를 남긴다(context는 ServiceLog).
void ServiceWorldEnded(void* context, World& world) noexcept {
    (void)world;
    static_cast<ServiceLog*>(context)->Push(WorldEndedEvent);
}

EditorWorldService MakeService(StringView name, ServiceProbe& probe) noexcept {
    return {.name = name, .started = &ProbeStarted, .ended = &ProbeEnded, .context = &probe};
}

// 서비스 시작 실패 Error를 센다.
class ServiceLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "EditorBackend" && event.level == LogLevel::Error &&
            event.message.StartsWith(ServiceStartFailedPrefix, StringComparison::CaseSensitive)) {
            ++startFailed;
        }

        return Result<void>::Success();
    }

    uint32 startFailed = 0;
};

// 서비스 시작 실패 Error를 받는 수동 로그 시스템이다.
struct ServiceErrorLogs {
    ServiceErrorLogs() noexcept : logs(allocator, SessionLogs::MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    SystemAllocator allocator;
    ServiceLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 서비스 목록을 단 세션 장면이다(목록이 세션보다 오래 산다 — 세션을 먼저 부순다).
struct ServiceScene {
    explicit ServiceScene(AssetEnv& env) noexcept : services(env.allocator), scene(env) {
        log.services = &services;
    }

    bool Start(AssetEnv& env, EditorWorldEndHook worldEnded = {}) noexcept {
        if (!scene.Start(env, nullptr, nullptr, {}, worldEnded, nullptr, &services)) {
            return false;
        }

        log.levels = scene.levels.Get();
        return true;
    }

    EditorWorldServices services;
    LevelScene scene;
    ServiceLog log;
};

} // namespace

// 40.16절 4·5(EW1): 열기마다 등록 순서대로 시작하고, 놓는 길마다(다른 레벨 열기 앞의 닫기·Close·
// ClosePackage·세션 소멸) 정리 맨 앞에서 거꾸로 끝낸다 — 그때 문서·기록부·World가 살아 있다.
// started가 받는 기록부는 그 World 문서의 것이다.
TEST(EditorWorldServices_StartAndEndPerWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe second{.log = &setup.log, .id = 2};
    auto firstToken = setup.services.Add(MakeService("First", first));
    auto secondToken = setup.services.Add(MakeService("Second", second));
    REQUIRE(firstToken && secondToken);
    CHECK(setup.log.count == 0 && setup.services.Count() == 2);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2}));
    CHECK(first.world == levels.GetWorld() && second.world == levels.GetWorld());
    CHECK(first.history == &levels.Document()->History());
    CHECK(setup.services.OpenWorld() == levels.GetWorld());

    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(setup.log.Is({1, 2, -2, -1, 1, 2}));
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 2, -2, -1, 1, 2, -2, -1}));
    CHECK(setup.services.OpenWorld() == nullptr);
    // 열린 World가 없으면 닫아도 서비스가 불리지 않는다.
    REQUIRE(levels.Close());
    CHECK(setup.log.count == 8);

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.ClosePackage(FixedId(MainLevelId), false));
    CHECK(setup.log.Is({1, 2, -2, -1}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    setup.scene.base.session.SetPackageCloser(nullptr);
    setup.scene.levels.Reset();
    CHECK(setup.log.Is({1, 2, -2, -1}));
    CHECK(setup.log.endedWhileAlive);
    CHECK(setup.services.OpenWorld() == nullptr);
}

// 40.16절 4·5: World가 열린 동안 Add하면 바로 시작하고(끝에 붙는다 — 닫을 때 맨 먼저 끝난다),
// 토큰을 놓으면 바로 끝낸다. World가 없을 때 놓으면 ended 없이 빠진다. 옮긴 토큰도 같은 등록을
// 쥔다.
TEST(EditorWorldServices_LateAddAndRelease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe late{.log = &setup.log, .id = 3};
    auto firstToken = setup.services.Add(MakeService("First", first));
    REQUIRE(firstToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));

    auto lateToken = setup.services.Add(MakeService("Late", late));
    REQUIRE(lateToken);
    CHECK(setup.log.Is({1, 3}) && late.world == levels.GetWorld());
    CHECK(late.history == &levels.Document()->History());
    EditorWorldServiceToken moved = Move(lateToken.Value());
    CHECK(moved.IsActive() && !lateToken.Value().IsActive());
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 3, -3, -1}));

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    moved.Reset();
    CHECK(setup.log.Is({1, 3, -3, -1, 1, 3, -3}));
    CHECK(!moved.IsActive() && setup.services.Count() == 1);
    moved.Reset();
    CHECK(setup.log.count == 7);
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 3, -3, -1, 1, 3, -3, -1}));

    // World 없이 놓기는 ended가 없다.
    firstToken.Value().Reset();
    CHECK(setup.log.count == 8 && setup.services.Count() == 0);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.count == 8);
    CHECK(setup.log.endedWhileAlive);
}

// 40.16절 4·5: 시작 실패 — 앞서 시작한 것만 거꾸로 끝나고 뒤 것은 불리지 않으며, 서비스 이름과 함께
// Error가 남고 Open은 그 오류로 실패해 정리된다(열린 레벨 없음·세대 그대로·이 호출이 연 패키지
// 닫힘). 다음 열기는 처음부터 다시 시작한다. 열린 World에 늦게 Add한 서비스가 실패하면 그 오류이고
// 등록되지 않는다.
TEST(EditorWorldServices_StartFailureFailsOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceErrorLogs capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe second{.log = &setup.log, .id = 2, .fail = true};
    ServiceProbe third{.log = &setup.log, .id = 3};
    auto firstToken = setup.services.Add(MakeService("First", first));
    auto secondToken = setup.services.Add(MakeService("Second", second));
    auto thirdToken = setup.services.Add(MakeService("Third", third));
    REQUIRE(firstToken && secondToken && thirdToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;

    CHECK(levels.Open(FixedId(MainLevelId)).Error() == ServiceStartError);
    (void)capture.logs.Pump();
    CHECK(setup.log.Is({1, 2, -1}));
    CHECK(capture.sink.startFailed == 1);
    CHECK(!levels.IsOpen() && levels.GetWorld() == nullptr && levels.Generation() == 0);
    CHECK(setup.scene.Info(MainLevelId) == nullptr);
    CHECK(setup.services.OpenWorld() == nullptr);

    second.fail = false;
    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2, 3}));

    ServiceProbe failing{.log = &setup.log, .id = 4, .fail = true};
    auto rejected = setup.services.Add(MakeService("Failing", failing));
    CHECK(!rejected && rejected.Error() == ServiceStartError);
    CHECK(setup.log.Is({1, 2, 3, 4}) && setup.services.Count() == 3);
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 2, 3, 4, -3, -2, -1}));
}

// 40.16절 4·5: started·ended가 비면 InvalidArgument, 서비스 콜백 안의 Add는 Busy다 — 세션 열기의
// started, 열린 World에 늦게 단 서비스의 started, ended 모두(바깥 등록은 그대로 시작·끝난다).
TEST(EditorWorldServices_AddChecks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe probe{.log = &setup.log, .id = 1};
    EditorWorldService noStart = MakeService("NoStart", probe);
    noStart.started = nullptr;
    EditorWorldService noEnd = MakeService("NoEnd", probe);
    noEnd.ended = nullptr;
    auto missingStart = setup.services.Add(noStart);
    auto missingEnd = setup.services.Add(noEnd);
    CHECK(!missingStart && missingStart.Error() == ErrorCode::InvalidArgument);
    CHECK(!missingEnd && missingEnd.Error() == ErrorCode::InvalidArgument);
    CHECK(setup.services.Count() == 0);

    ServiceProbe inner{.log = &setup.log, .id = 2};
    const EditorWorldService innerService = MakeService("Inner", inner);
    probe.addInside = &innerService;
    auto token = setup.services.Add(MakeService("Outer", probe));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.scene.levels->Open(FixedId(MainLevelId)));
    CHECK(probe.insideAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1}) && setup.services.Count() == 1);
    CHECK(!setup.services.IsCalling());

    ServiceProbe late{.log = &setup.log, .id = 3, .addInside = &innerService};
    auto lateToken = setup.services.Add(MakeService("Late", late));
    REQUIRE(lateToken);
    CHECK(late.insideAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1, 3}) && setup.services.Count() == 2);

    probe.addInsideEnded = &innerService;
    REQUIRE(setup.scene.levels->Close());
    CHECK(probe.endedAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1, 3, -3, -1}) && setup.services.Count() == 2);
    CHECK(!setup.services.IsCalling());
}

// 40.16절 4·5(개정 34): started에서 단 닫기 직전 구독은 그 World의 Transaction마다 불리고,
// ended에서 떼면 같은 기록부의 다음 Transaction에 불리지 않는다(토큰을 놓아 World가 열린 채
// 끝낸다). 뗐으므로 같은 기록부에 다시 달 수 있다(남았으면 AddClosingListener가 InvalidArgument라
// Add가 실패한다).
TEST(EditorWorldServices_ClosingListenerLifetime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe merge{.log = &setup.log, .id = 1, .listen = true};
    auto token = setup.services.Add(MakeService("Merge", merge));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(merge.listening);
    TransactionHistory& history = levels.Document()->History();

    auto first = history.Begin("First");
    REQUIRE(first);
    REQUIRE(history.End(first.Value()));
    CHECK(merge.closing.calls == 1);

    token.Value().Reset();
    CHECK(setup.log.Is({1, -1}) && !merge.listening);
    auto second = history.Begin("Second");
    REQUIRE(second);
    REQUIRE(history.End(second.Value()));
    CHECK(merge.closing.calls == 1);

    auto again = setup.services.Add(MakeService("Merge", merge));
    REQUIRE(again);
    CHECK(merge.listening && merge.history == &history);
    auto third = history.Begin("Third");
    REQUIRE(third);
    REQUIRE(history.End(third.Value()));
    CHECK(merge.closing.calls == 2);

    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, -1, 1, -1}) && !merge.listening);
    CHECK(setup.log.endedWhileAlive);
}

// 40.16절 4·5(개정 34): 놓는 길마다 서비스 끝(EndWorld)이 편집 World 끝 hook(worldEnded)보다
// 먼저다.
TEST(EditorWorldServices_EndBeforeWorldEndHook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe probe{.log = &setup.log, .id = 1};
    auto token = setup.services.Add(MakeService("Probe", probe));
    REQUIRE(token);
    REQUIRE(setup.Start(env, {.ended = &ServiceWorldEnded, .context = &setup.log}));
    EditorLevelSession& levels = *setup.scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(setup.log.Is({1, -1, WorldEndedEvent, 1}));
    REQUIRE(levels.ClosePackage(FixedId(OtherLevelId), false));
    CHECK(setup.log.Is({1, -1, WorldEndedEvent, 1, -1, WorldEndedEvent}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, -1, WorldEndedEvent}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    setup.scene.base.session.SetPackageCloser(nullptr);
    setup.scene.levels.Reset();
    CHECK(setup.log.Is({1, -1, WorldEndedEvent}));
}

namespace {

// 저장 전 함수 기록의 표지다(시작 +id·끝 -id와 겹치지 않게 SavingEventBase + id).
constexpr int32 SavingEventBase = 100;
// 저장 전 함수가 기록 없이 쓰는 점수다(다시 열어 찾는다).
constexpr int32 SavedByHookScore = 77;

// 저장 전 함수 하나다(context — 시작·끝은 ServiceProbe).
struct SavingProbe {
    ServiceProbe service;
    AssetId level{};
    bool copy = false;
    uint32 calls = 0;
    // 있으면 저장 전 함수 안에서 기록 없는 편집 구간을 열고 이 Actor의 점수를 편집 기반(EditField —
    // origin Propagation)으로 쓴다. scorePath는 SaveActor의 score 경로다.
    ObjectHandle scoreActor{};
    const PropertyPathBuffer* scorePath = nullptr;
    bool scoreWritten = false;
    // 있으면 저장 전 함수 안에서 기록 없는 편집 구간을 열고 이 Actor를 Settle 없이 없앤다(World가
    // 정착하지 않는다 — 저장은 Busy여야 한다).
    ObjectHandle destroyActor{};
    // 참이면 저장 전 함수 안에서 Add·같은 세션 저장을 해 본다(둘 다 Busy여야 한다).
    bool tryInside = false;
    ErrorCode insideAdd = ErrorCode::None;
    ErrorCode insideSave = ErrorCode::None;
    ErrorCode insideCopy = ErrorCode::None;
};

// 기록부의 Unrecorded 통지를 센다.
class SavingUnrecordedCounter final : public editor::TransactionListener {
public:
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
        if (event.kind == editor::TransactionEventKind::Unrecorded) {
            ++count;
        }
    }

    uint32 count = 0;
};

Result<void> SavingStarted(void* context, World& world, TransactionHistory& history) noexcept {
    return ProbeStarted(&static_cast<SavingProbe*>(context)->service, world, history);
}

void SavingEnded(void* context, World& world) noexcept {
    ProbeEnded(&static_cast<SavingProbe*>(context)->service, world);
}

void SavingCalled(void* context, World& world, AssetId level, bool copy) noexcept {
    auto& probe = *static_cast<SavingProbe*>(context);
    ServiceLog& log = *probe.service.log;
    log.Push(SavingEventBase + probe.service.id);
    ++probe.calls;
    probe.level = level;
    probe.copy = copy;
    if (!probe.scoreActor.IsNull() && probe.scorePath != nullptr) {
        auto scope = probe.service.history->BeginUnrecorded();
        if (scope) {
            SystemAllocator allocator;
            FieldValue field(allocator);
            field.kind = ValueKind::Int32;
            field.signedInteger = SavedByHookScore;
            const ObjectHandle objects[] = {probe.scoreActor};
            auto edited =
                EditField(world.Objects(), world.Access(), objects, probe.scorePath->View(), field,
                          EditChangeKind::Committed, EditOrigin::Propagation);
            probe.scoreWritten = edited && edited.Value().written == 1;
        }

        // 병합 처리처럼 바꾼 World를 스스로 정착시킨다(40.17절 1).
        if (!world.IsSettled()) {
            (void)world.Settle();
        }
    }

    if (!probe.destroyActor.IsNull()) {
        auto scope = probe.service.history->BeginUnrecorded();
        if (scope) {
            (void)world.DestroyActor(probe.destroyActor);
        }
    }

    if (probe.tryInside) {
        ServiceProbe other{.log = &log, .id = 9};
        auto added = log.services->Add(MakeService("Inside", other));
        probe.insideAdd = added ? ErrorCode::None : added.Error();
        auto saved = log.levels->Save();
        probe.insideSave = saved ? ErrorCode::None : saved.Error();
        auto copied =
            log.levels->Document()->Autosave().WriteLevelCopy(level, "inside-copy", nullptr);
        probe.insideCopy = copied ? ErrorCode::None : copied.Error();
    }
}

EditorWorldService MakeSavingService(StringView name, SavingProbe& probe) noexcept {
    return {.name = name,
            .started = &SavingStarted,
            .ended = &SavingEnded,
            .saving = &SavingCalled,
            .context = &probe};
}

} // namespace

// 40.17절 1·4(PS1): 문서 저장과 자동 저장 사본 직전에 시작한 서비스의 저장 전 함수가 등록 순으로
// 불리고(비운 함수는 건너뜀) level·copy가 맞다. 그 안의 Add·같은 세션 저장·같은 문서 사본 쓰기는
// Busy다. 깨끗한 패키지에서 저장 전 함수가 기록 없는 편집 구간으로 쓴 값은 저장 중 Unrecorded 통지
// 하나로 패키지를 dirty로 두고, 저장 뒤 깨끗하며, 다시 열면 남아 있다(개정 36).
TEST(EditorWorldServices_SavingBeforeSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    SavingProbe first{.service = {.log = &setup.log, .id = 1}};
    ServiceProbe plain{.log = &setup.log, .id = 2};
    SavingProbe third{.service = {.log = &setup.log, .id = 3}};
    auto firstToken = setup.services.Add(MakeSavingService("First", first));
    auto plainToken = setup.services.Add(MakeService("Plain", plain));
    auto thirdToken = setup.services.Add(MakeSavingService("Third", third));
    REQUIRE(firstToken && plainToken && thirdToken);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = LevelAutosaveMinutes;
    editor::AutosaveService autosave(scene.allocator, scene.base.session.Packages(),
                                     platform::PhysicalFileSystem(), scene.base.session.Layout(),
                                     settings);
    const DateTime start = DateTime::TryFromUnixSeconds(LevelAutosaveStartUnixSeconds).Value();
    REQUIRE(autosave.Start(start));
    REQUIRE(levels.SetAutosave(&autosave));

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2, 3}));
    const ObjectHandle actor = scene.Spawn();
    REQUIRE(!actor.IsNull());
    auto ticked = autosave.Tick(
        start + TimeSpan::FromTicks(LevelAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                    TimeSpan::TicksPerSecond));
    REQUIRE(ticked);
    CHECK(ticked.Value().written == 1);
    CHECK(setup.log.Is({1, 2, 3, 101, 103}));
    CHECK(first.copy && third.copy && first.level == FixedId(MainLevelId));

    first.tryInside = true;
    REQUIRE(scene.SaveSettled());
    CHECK(setup.log.Is({1, 2, 3, 101, 103, 101, 103}));
    CHECK(!first.copy && !third.copy && third.level == FixedId(MainLevelId));
    CHECK(first.insideAdd == ErrorCode::Busy && first.insideSave == ErrorCode::Busy);
    CHECK(first.insideCopy == ErrorCode::Busy);
    CHECK(!levels.IsDirty());

    first.tryInside = false;
    PropertyPathBuffer scorePath;
    auto lease = env.types.Acquire(TypeIdOf<SaveActor>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("score"), scorePath));
    third.scoreActor = actor;
    third.scorePath = &scorePath;
    SavingUnrecordedCounter unrecorded;
    TransactionHistory& history = levels.Document()->History();
    REQUIRE(history.AddListener(unrecorded));
    const bool saved = static_cast<bool>(levels.Save());
    history.RemoveListener(unrecorded);
    REQUIRE(saved);
    CHECK(unrecorded.count == 1);
    CHECK(third.scoreWritten && !levels.IsDirty());
    CHECK(setup.services.Count() == 3);

    // 저장된 패키지에 저장 전 함수가 쓴 값이 있다.
    REQUIRE(levels.Close(true));
    REQUIRE(levels.SetAutosave(nullptr));
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(!scene.FindByScore(SavedByHookScore).IsNull());
    REQUIRE(levels.Close());
    REQUIRE(autosave.Shutdown(true));
}

// 40.17절 1·4(PS1): 열린 World가 없으면 저장 전 함수를 부르지 않고, 열린 World에 늦게 단 서비스가
// 시작에 실패하면 등록되지 않아 불리지 않는다. 저장 전 함수가 World를 바꾸고 정착시키지 않으면
// 저장은 Busy다(패키지는 dirty로 남는다). 정착시킨 뒤 다시 저장하면 성공한다.
TEST(EditorWorldServices_SavingSkipsAndUnsettled) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    SavingProbe first{.service = {.log = &setup.log, .id = 1}};
    auto firstToken = setup.services.Add(MakeSavingService("First", first));
    REQUIRE(firstToken);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;

    setup.services.NotifySaving(FixedId(MainLevelId), false);
    CHECK(first.calls == 0 && setup.log.count == 0);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    SavingProbe failing{.service = {.log = &setup.log, .id = 4, .fail = true}};
    auto rejected = setup.services.Add(MakeSavingService("Failing", failing));
    CHECK(!rejected && rejected.Error() == ServiceStartError);
    const ObjectHandle kept = scene.Spawn();
    const ObjectHandle doomed = scene.Spawn();
    REQUIRE(!kept.IsNull() && !doomed.IsNull());
    REQUIRE(scene.SaveSettled());
    CHECK(setup.log.Is({1, 4, 101}));
    CHECK(failing.calls == 0 && first.calls == 1);

    REQUIRE(!scene.Spawn().IsNull());
    World& world = *levels.GetWorld();
    REQUIRE(world.Settle());
    first.destroyActor = doomed;
    auto unsettled = levels.Save();
    CHECK(!unsettled && unsettled.Error() == ErrorCode::Busy);
    CHECK(first.calls == 2 && levels.IsDirty() && !world.IsSettled());

    first.destroyActor = {};
    REQUIRE(scene.SaveSettled());
    CHECK(first.calls == 3 && !levels.IsDirty());
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.OpenResult().actors == 2);
    REQUIRE(levels.Close());
}

namespace {

// 서비스가 연 결과다(아직 부르지 않았으면 called가 거짓).
struct AssetOpenSite {
    bool called = false;
    ErrorCode error = ErrorCode::None;
    ObjectHandle handle{};
};

// 에셋을 여는 서비스 하나다(context — 지형 병합 처리기가 layer info를 여는 자리). 시작·끝은
// ServiceProbe가 기록하고, 기록부의 닫기 직전 통지·UndoApplied 구독 안에서도 연다.
struct AssetProbe;

class AssetClosingOpener final : public TransactionClosingListener {
public:
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override;

    AssetProbe* probe = nullptr;
};

class AssetUndoOpener final : public editor::TransactionListener {
public:
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;

    AssetProbe* probe = nullptr;
};

struct AssetProbe {
    ServiceProbe service;
    AssetId target{};
    // 참이면 started에서 기록부에 두 구독을 단다(ended에서 뗀다).
    bool listen = false;
    AssetClosingOpener closing{};
    AssetUndoOpener undo{};
    AssetOpenSite started{};
    AssetOpenSite closed{};
    AssetOpenSite undone{};
    AssetOpenSite saving{};
    AssetOpenSite ended{};
};

void OpenFromService(AssetProbe& probe, AssetOpenSite& site) noexcept {
    auto opened = probe.service.log->services->OpenAsset(probe.target);
    site.called = true;
    site.error = opened ? ErrorCode::None : opened.Error();
    site.handle = opened ? opened.Value() : ObjectHandle{};
}

void AssetClosingOpener::OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept {
    (void)history;
    (void)id;
    OpenFromService(*probe, probe->closed);
}

void AssetUndoOpener::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    if (event.kind == editor::TransactionEventKind::UndoApplied) {
        OpenFromService(*probe, probe->undone);
    }
}

Result<void> AssetStarted(void* context, World& world, TransactionHistory& history) noexcept {
    auto& probe = *static_cast<AssetProbe*>(context);
    if (auto started = ProbeStarted(&probe.service, world, history); !started) {
        return started;
    }

    OpenFromService(probe, probe.started);
    if (probe.listen) {
        probe.closing.probe = &probe;
        probe.undo.probe = &probe;
        if (auto listened = history.AddClosingListener(probe.closing); !listened) {
            return listened;
        }

        if (auto listened = history.AddListener(probe.undo); !listened) {
            history.RemoveClosingListener(probe.closing);
            return listened;
        }
    }

    return Result<void>::Success();
}

void AssetEnded(void* context, World& world) noexcept {
    auto& probe = *static_cast<AssetProbe*>(context);
    if (probe.listen) {
        probe.service.history->RemoveClosingListener(probe.closing);
        probe.service.history->RemoveListener(probe.undo);
    }

    OpenFromService(probe, probe.ended);
    ProbeEnded(&probe.service, world);
}

void AssetSaving(void* context, World& world, AssetId level, bool copy) noexcept {
    (void)world;
    (void)level;
    (void)copy;
    auto& probe = *static_cast<AssetProbe*>(context);
    OpenFromService(probe, probe.saving);
}

EditorWorldService MakeAssetService(StringView name, AssetProbe& probe) noexcept {
    return {.name = name,
            .started = &AssetStarted,
            .ended = &AssetEnded,
            .saving = &AssetSaving,
            .context = &probe};
}

// handle이 패키지 집합에서 아직 살아 있는지다.
bool AssetAlive(EditorPackageSet& set, ObjectHandle handle) noexcept {
    return static_cast<bool>(set.Registry().Resolve(set.Access(), handle));
}

} // namespace

// 40.18절 1·3·5(WA1): World가 없으면 NotReady다. started 안에서 레벨이 아닌 에셋을 열고, 같은
// 에셋은 같은 handle, 논리 경로로도 같은 handle이다. 없는 id는 NotFound(진단 None)다. 집합이 닫은
// 패키지의 옛 handle은 해석되지 않는다. 닫기 직전 통지·UndoApplied 구독·기록 없는 편집 구간·저장 전
// 함수 안에서는 자리마다 직전에 닫아 둔 패키지를 새로 열고(인스턴스 만들기 경로), World
// 기록부(undo·redo 수·idle, 구간의 dirty·통지)는 그대로다. ended 안은 Busy다(세션 닫기·토큰 놓기).
TEST(EditorWorldServices_OpenAssetSites) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    AssetProbe merge{
        .service = {.log = &setup.log, .id = 1}, .target = FixedId(PlainAssetId), .listen = true};
    auto token = setup.services.Add(MakeAssetService("Merge", merge));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    EditorPackageSet& set = scene.base.session.Packages();
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(set.Close(FixedId(PlainAssetId)));

    auto early = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(!early && early.Error() == ErrorCode::NotReady);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(merge.started.called && merge.started.error == ErrorCode::None);
    const ObjectHandle first = merge.started.handle;
    REQUIRE(!first.IsNull() && AssetAlive(set, first));
    auto again = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(again && again.Value() == first);
    auto path = ParseLogicalPath(scene.allocator, PlainAssetPath);
    REQUIRE(path);
    auto byPath = setup.services.OpenAsset(path.Value());
    CHECK(byPath && byPath.Value() == first);
    AssetDiagnostic failure;
    failure.code = AssetDiagnosticCode::CorruptPackage;
    auto missing = setup.services.OpenAsset(FixedId(UnknownId), nullptr, &failure);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::None);

    // 집합이 닫은 패키지의 handle은 해석되지 않는다 — 닫기 직전 통지 안에서 새로 연다(그
    // Transaction 하나만 늘어난다).
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    CHECK(!AssetAlive(set, first));
    TransactionHistory& history = levels.Document()->History();
    const usize undoBefore = history.UndoCount();
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(merge.closed.called && merge.closed.error == ErrorCode::None);
    CHECK(!merge.closed.handle.IsNull() && merge.closed.handle != first);
    CHECK(AssetAlive(set, merge.closed.handle));
    CHECK(history.UndoCount() == undoBefore + 1 && history.RedoCount() == 0);
    CHECK(history.CheckIdle().IsOk());

    // UndoApplied 구독 안에서 새로 연다 — undo 하나만 옮겨지고 redo가 남는다.
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    REQUIRE(history.Undo());
    CHECK(merge.undone.called && merge.undone.error == ErrorCode::None);
    CHECK(!merge.undone.handle.IsNull() && merge.undone.handle != merge.closed.handle);
    CHECK(AssetAlive(set, merge.undone.handle));
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);
    CHECK(history.CheckIdle().IsOk());

    // 기록 없는 편집 구간 안에서 새로 열어도 World 기록부에 아무것도 남지 않는다(닫을 때 통지
    // 없음).
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    SavingUnrecordedCounter unrecorded;
    REQUIRE(history.AddListener(unrecorded));
    const bool dirtyBefore = levels.IsDirty();
    ObjectHandle inside{};
    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        auto opened = setup.services.OpenAsset(FixedId(PlainAssetId));
        CHECK(opened);
        inside = opened ? opened.Value() : ObjectHandle{};
    }

    CHECK(!inside.IsNull() && inside != merge.undone.handle && AssetAlive(set, inside));
    CHECK(unrecorded.count == 0 && levels.IsDirty() == dirtyBefore);
    CHECK(history.CheckIdle().IsOk());
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);
    history.RemoveListener(unrecorded);

    // 저장 전 함수 안에서 새로 연다 — 기록부는 그대로다.
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    REQUIRE(scene.SaveSettled());
    CHECK(merge.saving.called && merge.saving.error == ErrorCode::None);
    CHECK(!merge.saving.handle.IsNull() && merge.saving.handle != inside);
    CHECK(AssetAlive(set, merge.saving.handle));
    CHECK(history.CheckIdle().IsOk());
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);

    // 늦게 단 서비스의 토큰을 놓으면 그 ended 안의 열기도 Busy다.
    AssetProbe late{.service = {.log = &setup.log, .id = 2}, .target = FixedId(PlainAssetId)};
    auto lateToken = setup.services.Add(MakeAssetService("Late", late));
    REQUIRE(lateToken);
    CHECK(late.started.called && late.started.error == ErrorCode::None);
    CHECK(late.started.handle == merge.saving.handle);
    lateToken.Value().Reset();
    CHECK(late.ended.called && late.ended.error == ErrorCode::Busy);

    REQUIRE(levels.Close());
    CHECK(merge.ended.called && merge.ended.error == ErrorCode::Busy);
    auto after = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(!after && after.Error() == ErrorCode::NotReady);
    CHECK(setup.log.Is({1, 2, -2, -1}));
}

} // namespace editor_level_session_tests_file

#endif
