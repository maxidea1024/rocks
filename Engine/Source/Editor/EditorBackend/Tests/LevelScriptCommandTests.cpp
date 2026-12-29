#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/LevelScriptFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨 스크립트 명령 시험이다(Docs/Design/LevelScript 11.10절 LS4b): 판정 함수,
// SetLevelScript(만들기· 바꾸기·지우기의 선택과 undo·redo, 범위 이름, 거부, 실패 되돌리기),
// SpawnActor·DestroyObjects·폴더 거부, 기즈모 대상에서 빠짐.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_script_command_tests_file {

using editor::ActorFolders;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::IsLevelScriptActor;
using editor::LevelSelectionView;
using editor::SelectionMode;
using editor::WorldCommands;
using editor::WorldDocument;
using world_fixture::AbstractLevelScript;
using world_fixture::ColliderLevelScript;
using world_fixture::PlainLevelScript;
using world_fixture::TraceLevelScript;

namespace {

constexpr double ScriptCommandFrameSeconds = 1.0 / 60.0;
constexpr StringView UndeletableScriptWarning =
    "A level script can't be deleted as an actor; use Remove Level Script.";
constexpr StringView UnspawnableScriptWarning =
    "A level script belongs to its level and can't be spawned as an actor.";

// 거부 Warning을 원문마다 센다.
class ScriptCommandLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning) {
            undeletable += event.messageTemplate == UndeletableScriptWarning ? 1u : 0u;
            unspawnable += event.messageTemplate == UnspawnableScriptWarning ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 undeletable = 0;
    uint32 unspawnable = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다.
struct ScriptCommandLogCapture {
    ScriptCommandLogCapture() noexcept : logs(allocator, MakeConfig()) {
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        return logs.AddSink(sink).IsOk() && logs.Start().IsOk();
    }

    SystemAllocator allocator;
    ScriptCommandLogSink sink;
    LogSystem logs;
};

// World 하나와 그 문서·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
struct ScriptCommandFixture {
    ScriptCommandFixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelScriptCommands";
        desc.context = {0x4C53434Dull, 1u};
        desc.timeStep = {ScriptCommandFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~ScriptCommandFixture() {
        if (document) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        level = world->PersistentLevel();
        return true;
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        return header;
    }

    template <class T>
    CommandResult Set(bool select = false) noexcept {
        return structure.SetLevelScript(Header(), level, ClassRef<LevelScript>::Of<T>(), select);
    }

    CommandResult Remove() noexcept {
        return structure.SetLevelScript(Header(), level, ClassRef<LevelScript>());
    }

    ObjectHandle Script() const noexcept {
        return world->GetLevelScript(level);
    }

    ObjectHandle SpawnPlain() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    bool Select(Span<const ObjectHandle> objects) noexcept {
        return commands.Select(Header(), {SelectionMode::Replace, objects}).IsSuccess();
    }

    bool SelectionIs(Span<const ObjectHandle> expected) const noexcept {
        const Span<const ObjectHandle> elements = document->Selection().Elements();
        if (elements.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < expected.Size(); ++index) {
            if (elements[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    usize UndoCount() const noexcept {
        return document->History().UndoCount();
    }

    bool Undo() noexcept {
        return commands.Undo(Header()).IsSuccess();
    }

    bool Redo() noexcept {
        return commands.Redo(Header()).IsSuccess();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    ObjectHandle level;
    uint64 requests = 0;
};

} // namespace

// 판정: LevelScript 파생은 참, 보통 Actor와 레벨 스크립트의 Component는 거짓, 빈 handle은 오류다.
// 레벨 스크립트는 고를 수 있다(Details가 값을 편집한다).
TEST(LevelScriptActorCheck_Judges) {
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Set<PlainLevelScript>().IsSuccess());
    const ObjectHandle plain = fixture.SpawnPlain();
    auto part = fixture.world->AddComponent<SceneComponent>(fixture.Script());
    REQUIRE(!plain.IsNull() && part);
    const auto judge = [&fixture](ObjectHandle object) noexcept {
        auto script = IsLevelScriptActor(*fixture.world, object);
        CHECK(script.IsOk());
        return script.IsOk() && script.Value();
    };
    CHECK(judge(fixture.Script()) && !judge(plain) && !judge(part.Value()));
    CHECK(!judge(fixture.world->WorldSettingsActor()));
    CHECK(!IsLevelScriptActor(*fixture.world, ObjectHandle{}));
    CHECK(fixture.document->IsSelectable(fixture.Script()));
}

// 만들기·바꾸기·지우기는 기록 하나씩이고 이름이 맞다. 옛것을 고르고 있었으면 새것으로 옮겨 가고,
// 지우면 선택에서 빠진다. undo는 선택까지 되돌린다.
TEST(WorldCommands_SetLevelScriptFollowsSelection) {
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle other = fixture.SpawnPlain();
    REQUIRE(!other.IsNull());
    const ObjectHandle onlyOther[] = {other};
    REQUIRE(fixture.Select(onlyOther));
    const usize undoBefore = fixture.UndoCount();

    // select가 거짓이면 다른 것을 고른 선택은 그대로다.
    const CommandResult made = fixture.Set<PlainLevelScript>();
    REQUIRE(made.IsSuccess());
    const ObjectHandle first = made.created;
    CHECK(!first.IsNull() && fixture.Script() == first && fixture.SelectionIs(onlyOther));
    CHECK(fixture.UndoCount() == undoBefore + 1);
    CHECK(fixture.document->History().NextUndoTitle() == StringView("Set Level Script"));
    CHECK(made.revision == fixture.document->Revision());

    // 옛것과 다른 Actor를 함께 고르고 바꾸면 새것만 고른다.
    const ObjectHandle both[] = {other, first};
    REQUIRE(fixture.Select(both));
    const CommandResult replaced = fixture.Set<TraceLevelScript>();
    REQUIRE(replaced.IsSuccess());
    const ObjectHandle onlySecond[] = {replaced.created};
    CHECK(replaced.created != first && fixture.Script() == replaced.created);
    CHECK(fixture.SelectionIs(onlySecond));
    REQUIRE(fixture.Undo());
    CHECK(fixture.Script() == first && fixture.SelectionIs(both));
    REQUIRE(fixture.Redo());
    CHECK(fixture.Script() == onlySecond[0] && fixture.SelectionIs(onlySecond));

    // 레벨 스크립트의 Component를 고르고 지우면 선택이 빈다.
    auto part = fixture.world->AddComponent<SceneComponent>(onlySecond[0]);
    REQUIRE(part);
    const ObjectHandle withPart[] = {onlySecond[0], part.Value()};
    REQUIRE(fixture.Select(withPart));
    const usize beforeRemove = fixture.UndoCount();
    const CommandResult removed = fixture.Remove();
    REQUIRE(removed.IsSuccess());
    CHECK(removed.created.IsNull() && removed.selection.removed == 2);
    CHECK(fixture.Script().IsNull() && fixture.document->Selection().Count() == 0);
    CHECK(fixture.UndoCount() == beforeRemove + 1);
    CHECK(fixture.document->History().NextUndoTitle() == StringView("Remove Level Script"));
    REQUIRE(fixture.Undo());
    CHECK(fixture.Script() == onlySecond[0] && fixture.SelectionIs(withPart));

    // select가 참이면 만든 것을 고른다.
    REQUIRE(fixture.Select(onlyOther));
    const CommandResult picked = fixture.Set<PlainLevelScript>(true);
    REQUIRE(picked.IsSuccess());
    const ObjectHandle onlyPicked[] = {picked.created};
    CHECK(fixture.SelectionIs(onlyPicked));
}

// 거부는 아무것도 바꾸지 않는다: 추상 클래스, Level이 아닌 것, 옛 revision. 없는 것을 지우면 기록
// 없이 성공이다.
TEST(WorldCommands_SetLevelScriptRefusals) {
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    const usize emptyUndo = fixture.UndoCount();
    const CommandResult nothing = fixture.Remove();
    CHECK(nothing.IsSuccess() && nothing.created.IsNull());
    CHECK(fixture.UndoCount() == emptyUndo);

    REQUIRE(fixture.Set<PlainLevelScript>(true).IsSuccess());
    const ObjectHandle script = fixture.Script();
    const ObjectHandle onlyScript[] = {script};
    const usize undoBefore = fixture.UndoCount();
    const uint64 revision = fixture.document->Revision();

    const CommandResult abstract = fixture.Set<AbstractLevelScript>();
    CHECK(abstract.status == CommandStatus::Rejected &&
          abstract.issue == CommandIssue::InvalidValue &&
          abstract.error == ErrorCode::InvalidArgument);

    const ObjectHandle plain = fixture.SpawnPlain();
    REQUIRE(!plain.IsNull());
    const CommandResult notLevel =
        fixture.structure.SetLevelScript(fixture.Header(), plain, ClassRef<LevelScript>());
    CHECK(notLevel.status == CommandStatus::Rejected && notLevel.targetIndex == 0);
    const CommandResult noLevel =
        fixture.structure.SetLevelScript(fixture.Header(), ObjectHandle{}, ClassRef<LevelScript>());
    CHECK(noLevel.status == CommandStatus::Rejected);

    CommandHeader old = fixture.Header();
    old.expectedRevision = revision + 1;
    const CommandResult conflict =
        fixture.structure.SetLevelScript(old, fixture.level, ClassRef<LevelScript>());
    CHECK(conflict.status == CommandStatus::Conflict);

    CHECK(fixture.Script() == script && fixture.SelectionIs(onlyScript));
    CHECK(fixture.UndoCount() == undoBefore && fixture.document->Revision() == revision);
}

// 새것을 만들지 못하면: 명령이 연 범위는 취소돼 옛것과 선택이 돌아오고, 바깥 Transaction 안이면
// 선택만 되돌리고 바깥이 취소하면 돌아온다.
TEST(WorldCommands_SetLevelScriptRevertsAFailedCreate) {
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Set<PlainLevelScript>().IsSuccess());
    const ObjectHandle script = fixture.Script();
    const ObjectHandle other = fixture.SpawnPlain();
    REQUIRE(!other.IsNull());
    const ObjectHandle both[] = {script, other};
    REQUIRE(fixture.Select(both));
    const usize undoBefore = fixture.UndoCount();

    const CommandResult failed = fixture.Set<ColliderLevelScript>(true);
    CHECK(failed.status == CommandStatus::Failed && failed.error == ErrorCode::InvalidArgument);
    CHECK(failed.created.IsNull() && failed.selection.removed == 0);
    CHECK(fixture.Script() == script && fixture.SelectionIs(both));
    CHECK(fixture.UndoCount() == undoBefore);

    const CommandResult begun = fixture.commands.BeginTransaction(fixture.Header(), "Outer");
    REQUIRE(begun.IsSuccess());
    CommandHeader nested = fixture.Header();
    nested.transactionId = begun.transactionId;
    const CommandResult inner = fixture.structure.SetLevelScript(
        nested, fixture.level, ClassRef<LevelScript>::Of<ColliderLevelScript>());
    CHECK(inner.status == CommandStatus::Failed);
    // 옛것을 지운 기록은 바깥에 남아 있고, 선택에는 살아 있는 것만 돌아온다.
    const ObjectHandle onlyOther[] = {other};
    CHECK(fixture.Script().IsNull() && fixture.SelectionIs(onlyOther));
    REQUIRE(fixture.document->History().Cancel(begun.transactionId));
    CHECK(fixture.Script() == script && fixture.SelectionIs(both));
    CHECK(fixture.UndoCount() == undoBefore);
}

// Actor 명령은 레벨 스크립트를 받지 않는다: 만들기, 지우기(섞여 있으면 하나도 지우지 않음), 폴더
// 만들기·옮기기. 컴포넌트는 지울 수 있다.
TEST(WorldCommands_ActorCommandsRefuseLevelScripts) {
    ScriptCommandLogCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Set<PlainLevelScript>().IsSuccess());
    const ObjectHandle script = fixture.Script();
    const ObjectHandle doomed = fixture.SpawnPlain();
    REQUIRE(!doomed.IsNull());
    const usize undoBefore = fixture.UndoCount();

    const CommandResult spawned =
        fixture.structure.SpawnActor(fixture.Header(), ObjectTypeIdOf<PlainLevelScript>());
    CHECK(spawned.status == CommandStatus::Rejected && spawned.issue == CommandIssue::InvalidValue);
    const ObjectHandle mixed[] = {doomed, script};
    const CommandResult deleted = fixture.structure.DestroyObjects(fixture.Header(), mixed);
    CHECK(deleted.status == CommandStatus::Rejected &&
          deleted.issue == CommandIssue::InvalidTarget && deleted.targetIndex == 1);
    CHECK(fixture.document->Contains(doomed) && fixture.Script() == script);
    capture.logs.Pump();
    CHECK(capture.sink.undeletable == 1 && capture.sink.unspawnable == 1);

    const editor::ActorFolderTarget folders{.allocator = &fixture.allocator,
                                            .world = fixture.world.Get(),
                                            .document = fixture.document.Get(),
                                            .commands = &fixture.commands,
                                            .structure = &fixture.structure};
    Guid folder;
    const CommandResult created =
        ActorFolders::Create(folders, fixture.document->Revision(), Guid{}, mixed, {}, folder);
    CHECK(created.status == CommandStatus::Rejected &&
          created.issue == CommandIssue::InvalidTarget && created.targetIndex == 1);
    CHECK(fixture.UndoCount() == undoBefore);
    REQUIRE(ActorFolders::Create(folders, fixture.document->Revision(), Guid{}, {}, {}, folder)
                .IsSuccess());
    const ObjectHandle onlyScript[] = {script};
    const CommandResult moved =
        ActorFolders::MoveTo(folders, fixture.document->Revision(), folder, onlyScript, {});
    CHECK(moved.status == CommandStatus::Rejected && moved.issue == CommandIssue::InvalidTarget &&
          moved.targetIndex == 0);

    const CommandResult part =
        fixture.structure.AddComponent(fixture.Header(), script, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(part.IsSuccess());
    CHECK(fixture.world->GetOwningActor(part.created) == script);
}

// 기즈모: Component를 더해 루트가 생긴 레벨 스크립트도 옮길 것에 들지 않는다. 함께 고른 Actor는
// 그대로 든다.
TEST(LevelSelectionView_ManipulationRootsSkipLevelScripts) {
    ScriptCommandFixture fixture;
    REQUIRE(fixture.Start());
    REQUIRE(fixture.Set<PlainLevelScript>().IsSuccess());
    const ObjectHandle script = fixture.Script();
    const ObjectHandle plain = fixture.SpawnPlain();
    REQUIRE(!plain.IsNull());
    ObjectHandle roots[2];
    const ObjectHandle actors[] = {script, plain};
    for (usize index = 0; index < 2; ++index) {
        const CommandResult added = fixture.structure.AddComponent(
            fixture.Header(), actors[index], ObjectTypeIdOf<SceneComponent>());
        REQUIRE(added.IsSuccess());
        auto root = fixture.world->With<Actor>(
            actors[index], [](Actor& value) noexcept { return value.RootComponent(); });
        REQUIRE(root);
        roots[index] = root.Value();
        REQUIRE(roots[index] == added.created);
    }

    LevelSelectionView view(fixture.allocator);
    REQUIRE(view.Read(*fixture.world, actors));
    Array<ObjectHandle> movable(fixture.allocator);
    REQUIRE(view.ManipulationRoots(*fixture.world, movable));
    CHECK(movable.Size() == 1 && movable[0] == roots[1]);

    // 레벨 스크립트에 붙은 Actor도 함께 골랐을 때 옮긴다.
    REQUIRE(fixture.structure.Attach(fixture.Header(), roots[1], roots[0]).IsSuccess());
    REQUIRE(view.Read(*fixture.world, actors));
    REQUIRE(view.ManipulationRoots(*fixture.world, movable));
    CHECK(movable.Size() == 1 && movable[0] == roots[1]);
}

} // namespace level_script_command_tests_file

#endif
