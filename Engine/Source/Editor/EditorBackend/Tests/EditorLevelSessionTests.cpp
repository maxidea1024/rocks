#include "EditorLevelSessionTestSupport.h"
#include "PlacedPrefabTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetOperationRecord.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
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
// RocksStrata 40.5절 6 — WS1). 편집 World 서비스 시험은 EditorWorldServicesTests.cpp다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_level_session_tests_file {

using namespace rocks::editor_session_test;
using namespace rocks::editor_level_session_test;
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

// 부착 왕복에서 Actor를 알아보는 점수다.
constexpr int32 ParentScore = 2;
constexpr int32 ChildScore = 1;
// 편집 World subsystem 시험의 catalog 제공자 이름과 형 이름이다(40.5절 6).
constexpr StringView EditorSubsystemOwner = "EditorLevelSessionTests";
constexpr const char* PlainSubsystemName = "EditorTestPlain";
constexpr const char* GameOnlySubsystemName = "EditorTestGameOnly";
constexpr const char* EditorOnlySubsystemName = "EditorTestEditorOnly";
constexpr const char* GameDependentSubsystemName = "EditorTestGameDependent";
// 엔진 콘텐츠 레벨이다(MaterialEditor 5.7절 ME1b4 세부 7 — 쓸 수 없는 마운트).
constexpr uint64 EngineLevelId = 5711;
constexpr StringView EngineLevelPath = "/Engine/Maps/EngineLevel";
// 세션 로그 머리말이다(EditorLevelSession.cpp의 Info).
constexpr StringView NoCatalogPrefix = "The editor World opens without module subsystems";
constexpr StringView SkippedPrefix = "The editor World skipped";
// MarkReadOnlyContent의 dirty Warning 본문이다(EditableContent.cpp).
constexpr StringView ReadOnlyDirtyText = "is in read-only content and has unsaved changes";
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
        if (event.category != "EditorBackend") {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Warning) {
            if (event.message.Contains(ReadOnlyDirtyText, StringComparison::CaseSensitive)) {
                ++readOnlyDirty;
            }

            return Result<void>::Success();
        }

        if (event.level != LogLevel::Info) {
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
    uint32 readOnlyDirty = 0;
};

// 세션 로그를 받는 수동 로그 시스템이다.
struct SessionLogs {
    SessionLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        return ManualLogConfig();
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
        lastReadOnly = session.IsReadOnly();
    }

    void OnLevelClosing(EditorLevelSession& session) noexcept override {
        ++closings;
        // 문서와 World가 아직 있다.
        closingAlive = session.IsOpen() && session.Document() != nullptr &&
                       session.GetWorld() != nullptr && session.Generation() == lastGeneration;
    }

    uint32 calls = 0;
    uint32 closings = 0;
    bool closingAlive = false;
    uint64 lastGeneration = 0;
    // 알림 때 세션이 읽기 전용이었는지다(패널이 열림 알림에서 읽는 값).
    bool lastReadOnly = false;
};

// 보는 World가 바뀌는 차례를 적는다. 패널처럼 문서를 구독하고 놓을 때 푼다.
class SourceRecorder final : public editor::EditorWorldSourceListener,
                             private editor::DocumentListener {
public:
    void OnWorldReleasing(editor::EditorWorldSource& source) noexcept override {
        ++releases;
        releasedAlive = source.IsOpen() && source.GetWorld() != nullptr && document != nullptr &&
                        source.Document() == document;
        if (document != nullptr) {
            document->RemoveListener(*this);
            document = nullptr;
        }
    }

    void OnWorldChanged(editor::EditorWorldSource& source) noexcept override {
        ++changes;
        // 앞 문서는 이미 놓았다.
        changedAfterRelease = document == nullptr;
        generation = source.Generation();
        document = source.Document();
        if (document != nullptr && !document->AddListener(*this)) {
            document = nullptr;
        }
    }

    void OnFrameRequested(editor::EditorWorldSource& source,
                          Span<const ObjectHandle> objects) noexcept override {
        ++frames;
        framedAlive = source.IsOpen();
        framed = objects.Size();
    }

    void OnRevisionChanged(const editor::EditDocument&, uint64) noexcept override {
        ++revisions;
    }

    int32 releases = 0;
    int32 changes = 0;
    int32 frames = 0;
    int32 revisions = 0;
    usize framed = 0;
    uint64 generation = 0;
    bool releasedAlive = false;
    bool changedAfterRelease = false;
    bool framedAlive = false;
    editor::WorldDocument* document = nullptr;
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
    CHECK(levels.OpenResult().actors == 1);
    CHECK(levels.LevelPath(path) && path.View() == MainLevelPath);

    // 같은 레벨은 그대로다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.Generation() == 1 && listener.calls == 1);
    CHECK(listener.closings == 0);

    // 다른 레벨: 앞 것을 닫고(세대 하나) 연다(세대 하나).
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(levels.LevelId() == FixedId(OtherLevelId) && levels.Generation() == 3);
    CHECK(listener.calls == 3 && levels.Documents().Count() == 1);
    CHECK(listener.closings == 1 && listener.closingAlive);
    CHECK(scene.Info(MainLevelId) == nullptr && scene.Info(OtherLevelId) != nullptr);
    CHECK(levels.LevelPath(path) && path.View() == OtherLevelPath);

    REQUIRE(levels.Close());
    CHECK(!levels.IsOpen() && levels.Generation() == 4 && listener.calls == 4);
    CHECK(listener.closings == 2 && listener.closingAlive);
    CHECK(levels.Documents().Count() == 0 && levels.Document() == nullptr);
    CHECK(scene.Info(OtherLevelId) == nullptr);

    // 관찰자를 떼면 더 불리지 않는다.
    levels.RemoveListener(listener);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(listener.calls == 4 && levels.Generation() == 5);
}

// 연 레벨에서는 레벨에 놓은 prefab 인스턴스를 고칠 수 없다(Docs/Design/Prefab 16.45.16절). 보통
// Actor는 그대로 고친다.
TEST(EditorLevelSession_LocksPlacedPrefabs) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.Document()->ArePlacedPrefabsLocked());
    const ObjectHandle plain = scene.Spawn();
    const ObjectHandle placed = scene.Spawn();
    REQUIRE(!plain.IsNull() && !placed.IsNull());
    placed_prefab_test::PlacedPrefabMark mark(*levels.GetWorld());
    REQUIRE(mark.Place(placed));
    const ObjectHandle doomed[] = {placed};
    const editor::CommandResult refused =
        levels.StructureCommands().DestroyObjects(scene.Header(), doomed);
    CHECK(refused.status == editor::CommandStatus::Rejected &&
          refused.issue == editor::CommandIssue::PlacedPrefab);
    const ObjectHandle removed[] = {plain};
    CHECK(levels.StructureCommands().DestroyObjects(scene.Header(), removed).IsSuccess());
}

// 54장 STD370: 패널은 어느 World인지 모른 채 EditorWorldSource로 듣는다. 놓기 알림에서는 앞 문서와
// World가 살아 있고, 바뀜 알림은 그 뒤다. 맞추기 요청은 열린 것이 있을 때만 간다.
TEST(EditorLevelSession_TellsWorldSourceListeners) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorLevelSession& levels = *scene.levels;
    editor::EditorWorldSource& source = levels;
    SourceRecorder recorder;
    REQUIRE(source.AddListener(recorder));
    CHECK(source.AddListener(recorder).Error() == ErrorCode::InvalidArgument);
    source.RequestFrame({});
    source.RequestFrameSelection();
    CHECK(recorder.frames == 0);

    // 열 때는 놓을 것이 없다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(recorder.releases == 0 && recorder.changes == 1 && recorder.generation == 1);
    CHECK(source.IsOpen() && source.Document() == levels.Document());
    CHECK(source.GetWorld() == levels.GetWorld() && source.Level() == levels.Level());
    CHECK(source.Types() == levels.Types() && recorder.document == levels.Document());
    source.RequestFrameSelection();
    CHECK(recorder.frames == 1 && recorder.framedAlive && recorder.framed == 0);
    const ObjectHandle level[] = {levels.Level()};
    source.RequestFrame(level);
    CHECK(recorder.frames == 2 && recorder.framed == 1);

    // 다른 레벨: 앞 문서를 놓은 뒤 빈 상태와 새 레벨을 차례로 알린다.
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(recorder.releases == 1 && recorder.releasedAlive);
    CHECK(recorder.changes == 3 && recorder.changedAfterRelease && recorder.generation == 3);
    CHECK(recorder.document == levels.Document());

    REQUIRE(levels.Close());
    CHECK(recorder.releases == 2 && recorder.releasedAlive);
    CHECK(recorder.changes == 4 && recorder.document == nullptr);

    // 세션이 부서질 때는 놓기만 온다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(recorder.changes == 5);
    scene.levels.Reset();
    CHECK(recorder.releases == 3 && recorder.releasedAlive && recorder.changes == 5);
    CHECK(recorder.document == nullptr);
}

// 편집이 레벨 패키지를 dirty로 둔다. dirty면 다른 레벨 열기·닫기가 Busy이고 열린 레벨은 그대로다.
// 저장하면 깨끗하고(저장 수가 오른다), 깨끗한 레벨도 다시 저장하면 파일을 새로 쓴다. 버리고
// 닫으면 편집이 사라진다(다시 열면 저장한 상태).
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
    REQUIRE(scene.SaveSettled());
    CHECK(!levels.IsDirty() && scene.Info(MainLevelId)->saves == savesBefore + 2);

    // 저장하지 않은 둘째 Actor는 버리고 닫으면 사라진다.
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(levels.IsDirty());
    REQUIRE(levels.Close(true));
    CHECK(!levels.IsOpen() && scene.Info(MainLevelId) == nullptr);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.OpenResult().actors == 2 && !levels.IsDirty());
}

// 쓸 수 없는 콘텐츠의 레벨(MaterialEditor 5.7절 ME1b4 세부 7 — 셸 레벨 열기의 순서): 패키지를
// 먼저 열어 MarkReadOnlyContent로 표시한 뒤 세션을 열면 열림 알림 때 이미 읽기 전용이고, 세션은
// 그 패키지를 그대로 쓴다. 메모리 안 편집은 되지만 저장은 거부된다. 표시 전에 dirty면 Warning을
// 남긴다. `/Game` 레벨은 표시하지 않고, 열리지 않은 패키지는 NotFound다.
TEST(EditorLevelSession_EngineContentReadOnly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.MakeLevel(env, EngineLevelPath, EngineLevelId));
    EditorLevelSession& levels = *scene.levels;
    CountingListener listener;
    REQUIRE(levels.AddListener(listener));
    auto& set = scene.base.session.Packages();

    CHECK(editor::MarkReadOnlyContent(set, FixedId(EngineLevelId)).Error() == ErrorCode::NotFound);
    REQUIRE(set.Open(FixedId(EngineLevelId)));
    auto marked = editor::MarkReadOnlyContent(set, FixedId(EngineLevelId));
    REQUIRE(marked);
    CHECK(marked.Value() && scene.Info(EngineLevelId)->writeProtected &&
          !scene.Info(EngineLevelId)->readOnly);
    REQUIRE(levels.Open(FixedId(EngineLevelId)));
    CHECK(listener.calls == 1 && listener.lastReadOnly);
    CHECK(levels.IsReadOnly());
    // 다시 불러도 그대로 참이다(이미 읽기 전용).
    auto again = editor::MarkReadOnlyContent(set, FixedId(EngineLevelId));
    CHECK(again && again.Value());

    // 메모리 안 편집은 되고(dirty) 저장은 읽기 전용으로 거부된다.
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(levels.IsDirty());
    const uint64 savesBefore = scene.Info(EngineLevelId)->saves;
    CHECK(!scene.SaveSettled());
    CHECK(scene.Info(EngineLevelId)->saves == savesBefore && levels.IsDirty());
    REQUIRE(levels.Close(true));
    CHECK(scene.Info(EngineLevelId) == nullptr);

    // 표시 전에 이미 dirty면(열 때 원본 재구성 등) 저장할 수 없다는 Warning을 한 번 남기고
    // 표시한다.
    SessionLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    REQUIRE(set.Open(FixedId(EngineLevelId)));
    REQUIRE(set.MarkDirty(FixedId(EngineLevelId)));
    auto dirtyMarked = editor::MarkReadOnlyContent(set, FixedId(EngineLevelId));
    CHECK(dirtyMarked && dirtyMarked.Value() && scene.Info(EngineLevelId)->writeProtected);
    logs.Pump();
    CHECK(logs.sink.readOnlyDirty == 1);
    REQUIRE(set.Close(FixedId(EngineLevelId)));

    // `/Game` 레벨: 표시하지 않는다(거짓, 읽기 전용 아님).
    REQUIRE(set.Open(FixedId(MainLevelId)));
    auto game = editor::MarkReadOnlyContent(set, FixedId(MainLevelId));
    REQUIRE(game);
    CHECK(!game.Value() && !scene.Info(MainLevelId)->writeProtected);
    const uint32 callsBefore = listener.calls;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(listener.calls == callsBefore + 1 && !listener.lastReadOnly && !levels.IsReadOnly());
    levels.RemoveListener(listener);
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
    CHECK(levels.OpenResult().actors == 4);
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

// 참조하던 에셋이 사라진 레벨도 자동 저장과 저장이 되고 본문의 id를 지킨다(Docs/Design/AssetSystem
// 7.1절 33). 색인에는 Soft 의존이 남고, 대상이 돌아온 뒤 저장하면 Hard로 돌아온다. 그때
// 레벨은 깨끗하다(저장 안내대로 바꾼 것 없이 저장만 한다).
TEST(EditorLevelSession_SavesWithMissingAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    LevelScene scene(env);
    REQUIRE(scene.Start(env));
    EditorAssetSession& session = scene.base.session;
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(session.Packages().Close(FixedId(PlainAssetId)));
    auto dependency = [&]() noexcept {
        const AssetIndexEntry* entry = scene.base.Entry(MainLevelPath);
        if (entry != nullptr) {
            for (const PackageDependencyEntry& item : entry->dependencies) {
                if (item.asset == FixedId(PlainAssetId)) {
                    return item.kind;
                }
            }
        }

        return static_cast<PackageDependencyKind>(0);
    };

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    const ObjectHandle actor = scene.Spawn();
    REQUIRE(!actor.IsNull() && scene.SetScore(actor, ParentScore));
    REQUIRE(levels.GetWorld()->With<SaveActor>(actor, [](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(PlainAssetId), "").IsOk();
    }));
    REQUIRE(scene.SaveSettled());
    CHECK(dependency() == PackageDependencyKind::Hard);
    REQUIRE(levels.Close());
    if (session.Packages().Find(FixedId(PlainAssetId)) != nullptr) {
        REQUIRE(session.Packages().Close(FixedId(PlainAssetId)));
    }

    AssetOperationReport deleted(scene.allocator);
    REQUIRE(session.Delete(PlainAssetPath, AssetDeleteMode::Force, deleted));

    // 의존 목록의 칸이 비지만 본문의 id는 그대로다.
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(scene.Info(MainLevelId) != nullptr);
    CHECK(!scene.Info(MainLevelId)->openUnresolved.IsEmpty());
    CHECK(session.Packages().FirstUnresolved(*scene.Info(MainLevelId)) != nullptr);
    auto keepsId = [&]() noexcept {
        auto kept = levels.GetWorld()->With<SaveActor>(
            scene.FindByScore(ParentScore),
            [](SaveActor& value) noexcept { return value.asset.asset == FixedId(PlainAssetId); });
        return kept && kept.Value();
    };
    CHECK(keepsId());

    // 자동 저장이 건너뛰지 않는다.
    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = LevelAutosaveMinutes;
    editor::AutosaveService autosave(scene.allocator, session.Packages(),
                                     platform::PhysicalFileSystem(), session.Layout(), settings);
    const DateTime start = DateTime::TryFromUnixSeconds(LevelAutosaveStartUnixSeconds).Value();
    REQUIRE(autosave.Start(start));
    REQUIRE(levels.SetAutosave(&autosave));
    REQUIRE(!scene.Spawn().IsNull());
    auto ticked = autosave.Tick(
        start + TimeSpan::FromTicks(LevelAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                    TimeSpan::TicksPerSecond));
    REQUIRE(ticked);
    CHECK(ticked.Value().written == 1 && ticked.Value().failed == 0);
    REQUIRE(levels.SetAutosave(nullptr));
    REQUIRE(autosave.Shutdown(true));

    auto saved = levels.Save();
    REQUIRE(saved);
    CHECK(saved.Value().missingReferences == 1);
    CHECK(session.Packages().FirstUnresolved(*scene.Info(MainLevelId)) == nullptr);
    CHECK(dependency() == PackageDependencyKind::Soft);

    // 다시 열어도 id가 남고, 대상이 돌아온 뒤 저장하면 Hard다.
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(keepsId() && scene.Info(MainLevelId)->openUnresolved.IsEmpty());
    REQUIRE(session.Undo(deleted));
    REQUIRE(!levels.IsDirty());
    auto restored = levels.Save();
    REQUIRE(restored);
    CHECK(restored.Value().missingReferences == 0);
    CHECK(dependency() == PackageDependencyKind::Hard);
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
    CHECK(levels.OpenResult().actors == 1);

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

} // namespace editor_level_session_tests_file

#endif
