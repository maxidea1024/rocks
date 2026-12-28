#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// WorldSettings 선택·삭제·만들기 거부 시험이다(Docs/Design/RocksStrata/41-WorldSettingsPanel.ko.md
// 41.5절 0–2 — WSP1c): 판정 함수(파생 포함·오류 그대로), 선택 관문(넣는 쪽만 — unselectable 한
// 번·Warning, 그것만이면 그대로, Clear·Remove는 거르지 않음, 명령 밖 Apply도 막힘), DestroyObjects
// 전체 거부, SpawnActor·AddComponent 거부.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_settings_command_tests_file {

using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::IsListedInEditor;
using editor::IsWorldSettingsActor;
using editor::SelectionMode;
using editor::SelectionOutcome;
using editor::WorldCommands;
using editor::WorldDocument;
using world_fixture::ArenaWorldSettings;

namespace {

constexpr double SettingsCommandFrameSeconds = 1.0 / 60.0;
// 명령의 Warning 원문이다(EditCommands::Select·WorldCommands — 41.5절 1·2).
constexpr StringView UnselectableWarning =
    "{Count} objects cannot be selected (world settings or generated actors)";
constexpr StringView UndeletableWarning = "Can't delete or replace a level's world settings.";
constexpr StringView UnspawnableWarning =
    "A level's world settings are created with the level and can't be spawned.";
constexpr StringView NoComponentsWarning = "Can't add components to a level's world settings.";

// 명령 Warning을 원문마다 센다.
class SettingsCommandLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning) {
            unselectable += event.messageTemplate == UnselectableWarning ? 1u : 0u;
            undeletable += event.messageTemplate == UndeletableWarning ? 1u : 0u;
            unspawnable += event.messageTemplate == UnspawnableWarning ? 1u : 0u;
            noComponents += event.messageTemplate == NoComponentsWarning ? 1u : 0u;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 unselectable = 0;
    uint32 undeletable = 0;
    uint32 unspawnable = 0;
    uint32 noComponents = 0;
};

// 시험 하나 동안 설치하는 Manual LogSystem이다.
struct SettingsCommandLogCapture {
    SettingsCommandLogCapture() noexcept : logs(allocator, MakeConfig()) {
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
    SettingsCommandLogSink sink;
    LogSystem logs;
};

// 편집 World 하나와 그 문서·문서 표·명령이다(소멸: 명령 → 표 해제 → 문서 → World → 등록).
// settingsType이 있으면 Level의 WorldSettings가 그 형이다(프로젝트 WorldSettings 클래스).
struct Fixture {
    explicit Fixture(TypeId settingsType = TypeId{}) noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), worldCommands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldSettingsCommands";
        desc.context = {0x57534d44ull, 1};
        desc.timeStep = {SettingsCommandFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.worldSettingsType = settingsType;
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

    ~Fixture() {
        if (document) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && document && world->Initialize().IsOk() &&
               document->Start().IsOk() && documents.Register(*document).IsOk();
    }

    CommandHeader Header() noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        return header;
    }

    ObjectHandle SpawnPlain() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    bool SelectionIs(Span<const ObjectHandle> expected) const noexcept {
        const Span<const ObjectHandle> elements = document->Selection().Elements();
        if (elements.Size() != expected.Size()) {
            return false;
        }

        for (usize i = 0; i < expected.Size(); ++i) {
            if (elements[i] != expected[i]) {
                return false;
            }
        }

        return true;
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor([&count](ObjectHandle actor) noexcept {
            (void)actor;
            ++count;
        });
        return count;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands worldCommands;
    uint64 requests = 0;
};

bool IsSettings(Fixture& fixture, ObjectHandle object) noexcept {
    auto settings = IsWorldSettingsActor(*fixture.world, object);
    return settings && settings.Value();
}

bool IsNotSettings(Fixture& fixture, ObjectHandle object) noexcept {
    auto settings = IsWorldSettingsActor(*fixture.world, object);
    return settings && !settings.Value();
}

} // namespace

// 판정: 기본·프로젝트 파생 WorldSettings는 참, 보통 Actor·Component는 거짓, 빈 handle은 오류다.
// 문서 IsSelectable은 판정의 반대이고 판정 오류면 거짓이다.
TEST(WorldSettingsActorCheck_Judges) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle settings = fixture.world->WorldSettingsActor();
    const ObjectHandle plain = fixture.SpawnPlain();
    REQUIRE(!settings.IsNull() && !plain.IsNull());
    auto part = fixture.world->AddComponent<SceneComponent>(plain);
    REQUIRE(part);
    CHECK(IsSettings(fixture, settings));
    CHECK(IsNotSettings(fixture, plain) && IsNotSettings(fixture, part.Value()));
    CHECK(!IsWorldSettingsActor(*fixture.world, ObjectHandle{}));
    CHECK(!fixture.document->IsSelectable(settings));
    CHECK(fixture.document->IsSelectable(plain) && fixture.document->IsSelectable(part.Value()));
    CHECK(!fixture.document->IsSelectable(ObjectHandle{}));

    // 보이는 Actor의 판정이다(24.5절 세부 14): Component는 소유 Actor를 따르고 Level 같은 다른
    // 객체는 참이다. 빈 handle은 "보임"이 되지 않는다.
    auto listed = IsListedInEditor(*fixture.world, settings);
    CHECK(listed && !listed.Value());
    for (const ObjectHandle shown : {plain, part.Value(), fixture.world->PersistentLevel()}) {
        auto answer = IsListedInEditor(*fixture.world, shown);
        CHECK(answer && answer.Value());
    }

    CHECK(!IsListedInEditor(*fixture.world, ObjectHandle{}));

    Fixture arena(ObjectTypeIdOf<ArenaWorldSettings>());
    REQUIRE(arena.Start());
    const ObjectHandle arenaSettings = arena.world->WorldSettingsActor();
    REQUIRE(!arenaSettings.IsNull());
    REQUIRE(static_cast<bool>(arena.world->Resolve<ArenaWorldSettings>(arenaSettings)));
    CHECK(IsSettings(arena, arenaSettings) && !arena.document->IsSelectable(arenaSettings));
}

// 선택: WorldSettings만 주면 Replace·Add·Toggle 모두 바뀜·기록 없이 unselectable 1과 Warning 한 번
// (중복은 한 번), 섞이면 나머지만 고른다. Clear·Remove는 거르지 않는다(Warning 없음). 명령을
// 거치지 않는 Apply(만들며 고르기 등)도 같은 관문이다.
TEST(EditCommands_SelectSkipsUnselectable) {
    SettingsCommandLogCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle settings = fixture.world->WorldSettingsActor();
    const ObjectHandle first = fixture.SpawnPlain();
    const ObjectHandle second = fixture.SpawnPlain();
    REQUIRE(!settings.IsNull() && !first.IsNull() && !second.IsNull());

    const ObjectHandle chosen[] = {first};
    REQUIRE(
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, chosen}).IsSuccess());
    const usize undoBefore = fixture.document->History().UndoCount();
    const uint64 serialBefore = fixture.document->Selection().Serial();

    // WorldSettings만(중복 포함): Replace도 선택을 비우지 않는다.
    const ObjectHandle onlySettings[] = {settings, settings};
    for (const SelectionMode mode :
         {SelectionMode::Replace, SelectionMode::Add, SelectionMode::Toggle}) {
        const CommandResult only = fixture.commands.Select(fixture.Header(), {mode, onlySettings});
        CHECK(only.IsSuccess() && only.selection.unselectable == 1 && only.selection.skipped == 0 &&
              only.selection.added == 0 && only.selection.removed == 0);
    }

    CHECK(fixture.SelectionIs(chosen));
    CHECK(fixture.document->Selection().Serial() == serialBefore);
    CHECK(fixture.document->History().UndoCount() == undoBefore);
    capture.logs.Pump();
    CHECK(capture.sink.unselectable == 3);

    // 명령 밖 Apply도 넣지 못한다(Warning은 명령만 남긴다).
    auto direct = fixture.document->Selection().Apply({SelectionMode::Add, onlySettings});
    REQUIRE(direct);
    CHECK(direct.Value().unselectable == 1 && direct.Value().added == 0);
    CHECK(fixture.SelectionIs(chosen) && !fixture.document->Selection().Contains(settings));

    // 섞이면 나머지만: Replace는 second만, Add는 first를 더한다.
    const ObjectHandle mixed[] = {settings, second};
    const CommandResult replaced =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, mixed});
    CHECK(replaced.IsSuccess() && replaced.selection.unselectable == 1 &&
          replaced.selection.added == 1 && replaced.selection.removed == 1);
    const ObjectHandle onlySecond[] = {second};
    CHECK(fixture.SelectionIs(onlySecond));
    const ObjectHandle mixedAdd[] = {first, settings};
    const CommandResult added =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Add, mixedAdd});
    CHECK(added.IsSuccess() && added.selection.unselectable == 1 && added.selection.added == 1);
    const ObjectHandle both[] = {second, first};
    CHECK(fixture.SelectionIs(both));
    capture.logs.Pump();
    CHECK(capture.sink.unselectable == 5);

    // Remove·Clear는 거르지 않는다(Warning 없음).
    const CommandResult removed =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Remove, mixed});
    CHECK(removed.IsSuccess() && removed.selection.removed == 1 &&
          removed.selection.unselectable == 0);
    CHECK(fixture.SelectionIs(chosen));
    const CommandResult cleared =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Clear, onlySettings});
    CHECK(cleared.IsSuccess() && cleared.selection.removed == 1 &&
          cleared.selection.unselectable == 0);
    CHECK(fixture.document->Selection().Count() == 0);
    capture.logs.Pump();
    CHECK(capture.sink.unselectable == 5);
}

// 선택 거르기(51장 51.8절): 새로 고르는 것만 묻고 거부된 것만 뺀다. 모두 거부되면 Replace도 선택을
// 비우지 않고 기록이 없다. 이미 고른 것·Remove·Clear·실행 취소·명령 밖 Apply는 묻지 않는다.
TEST(EditCommands_SelectionFilter) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.SpawnPlain();
    const ObjectHandle second = fixture.SpawnPlain();
    const ObjectHandle third = fixture.SpawnPlain();
    REQUIRE(!first.IsNull() && !second.IsNull() && !third.IsNull());
    const ObjectHandle onlyFirst[] = {first};
    REQUIRE(
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, onlyFirst}).IsSuccess());

    // third만 받는다(first는 이미 골라져 있어 묻지 않아야 한다).
    usize asked = 0;
    bool askedSelected = false;
    bool askedOtherDocument = false;
    fixture.commands.SetSelectionFilter(editor::SelectionFilter::CreateLambda(
        [&](editor::DocumentId document, ObjectHandle object) noexcept {
            ++asked;
            askedSelected |= fixture.document->Selection().Contains(object);
            askedOtherDocument |= !(document == fixture.document->Id());
            return object == third;
        }));

    const usize undoBefore = fixture.document->History().UndoCount();
    const uint64 serialBefore = fixture.document->Selection().Serial();
    const ObjectHandle onlySecond[] = {second, second};
    for (const SelectionMode mode :
         {SelectionMode::Replace, SelectionMode::Add, SelectionMode::Toggle}) {
        const CommandResult refused = fixture.commands.Select(fixture.Header(), {mode, onlySecond});
        CHECK(refused.IsSuccess() && refused.selection.refused == 1 &&
              refused.selection.added == 0 && refused.selection.removed == 0);
    }

    CHECK(asked == 3);
    CHECK(fixture.SelectionIs(onlyFirst));
    CHECK(fixture.document->Selection().Serial() == serialBefore);
    CHECK(fixture.document->History().UndoCount() == undoBefore);

    // 섞이면 나머지로 바꾼다. 지금 골라져 있는 first는 묻지 않고 남는다.
    const ObjectHandle mixed[] = {first, second, third};
    const CommandResult replaced =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, mixed});
    CHECK(replaced.IsSuccess() && replaced.selection.refused == 1 &&
          replaced.selection.added == 1 && replaced.selection.removed == 0);
    const ObjectHandle firstAndThird[] = {first, third};
    CHECK(fixture.SelectionIs(firstAndThird));

    // 빼기와 비우기, 실행 취소는 묻지 않는다.
    const usize askedBefore = asked;
    CHECK(
        fixture.commands.Select(fixture.Header(), {SelectionMode::Toggle, onlyFirst}).IsSuccess());
    CHECK(fixture.commands.Select(fixture.Header(), {SelectionMode::Clear, {}}).IsSuccess());
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.SelectionIs(firstAndThird));
    CHECK(asked == askedBefore);

    // 명령 밖 Apply(만들며 고르기 등)는 거르지 않는다.
    auto direct = fixture.document->Selection().Apply({SelectionMode::Add, onlySecond});
    CHECK(direct && direct.Value().added == 1 && direct.Value().refused == 0);
    CHECK(asked == askedBefore);
    CHECK(!askedSelected && !askedOtherDocument);

    // 떼면 다시 모두 고른다.
    fixture.commands.SetSelectionFilter({});
    const CommandResult released =
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, onlySecond});
    CHECK(released.IsSuccess() && released.selection.refused == 0 && asked == askedBefore);
    CHECK(fixture.document->Selection().Count() == 1);
}

// 삭제: 대상에 WorldSettings가 있으면 그 번호로 거부하고 하나도 지우지 않는다(기록·선택 그대로,
// Warning 한 번). 빼고 다시 주면 지운다.
TEST(WorldCommands_DestroyRefusesWorldSettings) {
    SettingsCommandLogCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle settings = fixture.world->WorldSettingsActor();
    const ObjectHandle doomed = fixture.SpawnPlain();
    REQUIRE(!settings.IsNull() && !doomed.IsNull());
    const ObjectHandle chosen[] = {doomed};
    REQUIRE(
        fixture.commands.Select(fixture.Header(), {SelectionMode::Replace, chosen}).IsSuccess());
    const usize undoBefore = fixture.document->History().UndoCount();

    const ObjectHandle mixed[] = {doomed, settings};
    const CommandResult refused = fixture.worldCommands.DestroyObjects(fixture.Header(), mixed);
    CHECK(refused.status == CommandStatus::Rejected &&
          refused.issue == CommandIssue::InvalidTarget && refused.targetIndex == 1 &&
          refused.error == ErrorCode::InvalidArgument);
    CHECK(fixture.document->Contains(doomed) && fixture.document->Contains(settings));
    CHECK(fixture.world->WorldSettingsActor() == settings);
    CHECK(fixture.SelectionIs(chosen));
    CHECK(fixture.document->History().UndoCount() == undoBefore);

    const ObjectHandle onlySettings[] = {settings};
    const CommandResult alone =
        fixture.worldCommands.DestroyObjects(fixture.Header(), onlySettings);
    CHECK(alone.status == CommandStatus::Rejected && alone.issue == CommandIssue::InvalidTarget &&
          alone.targetIndex == 0 && alone.error == ErrorCode::InvalidArgument);
    CHECK(fixture.world->WorldSettingsActor() == settings);
    capture.logs.Pump();
    CHECK(capture.sink.undeletable == 2);

    const CommandResult deleted = fixture.worldCommands.DestroyObjects(fixture.Header(), chosen);
    CHECK(deleted.IsSuccess() && !fixture.document->Contains(doomed));
    CHECK(fixture.document->History().UndoCount() == undoBefore + 1);
    capture.logs.Pump();
    CHECK(capture.sink.undeletable == 2);
}

// 만들기: WorldSettings 형(기본·파생)은 SpawnActor가 거부하고(InvalidValue, 만든 것·기록 없음),
// WorldSettings에 Component를 붙이는 AddComponent는 InvalidTarget이다. 보통 Actor는 그대로 된다.
TEST(WorldCommands_SpawnAndAddComponentRefuseWorldSettings) {
    SettingsCommandLogCapture capture;
    REQUIRE(capture.Start());
    LogInstallScope installed(capture.logs);
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle settings = fixture.world->WorldSettingsActor();
    REQUIRE(!settings.IsNull());
    const usize actorsBefore = fixture.ActorCount();
    const usize undoBefore = fixture.document->History().UndoCount();

    for (const TypeId type :
         {ObjectTypeIdOf<WorldSettings>(), ObjectTypeIdOf<ArenaWorldSettings>()}) {
        const CommandResult spawned = fixture.worldCommands.SpawnActor(fixture.Header(), type);
        CHECK(spawned.status == CommandStatus::Rejected &&
              spawned.issue == CommandIssue::InvalidValue &&
              spawned.error == ErrorCode::InvalidArgument && spawned.created.IsNull());
    }

    CHECK(fixture.ActorCount() == actorsBefore);
    CHECK(fixture.document->History().UndoCount() == undoBefore);

    const CommandResult part = fixture.worldCommands.AddComponent(fixture.Header(), settings,
                                                                  ObjectTypeIdOf<SceneComponent>());
    CHECK(part.status == CommandStatus::Rejected && part.issue == CommandIssue::InvalidTarget &&
          part.targetIndex == 0 && part.error == ErrorCode::InvalidArgument &&
          part.created.IsNull());
    CHECK(fixture.document->History().UndoCount() == undoBefore);
    capture.logs.Pump();
    CHECK(capture.sink.unspawnable == 2 && capture.sink.noComponents == 1);

    const CommandResult plain =
        fixture.worldCommands.SpawnActor(fixture.Header(), ObjectTypeIdOf<Actor>(), {}, true);
    REQUIRE(plain.IsSuccess());
    const ObjectHandle created[] = {plain.created};
    CHECK(fixture.SelectionIs(created));
    CHECK(fixture.worldCommands
              .AddComponent(fixture.Header(), plain.created, ObjectTypeIdOf<SceneComponent>())
              .IsSuccess());
}

} // namespace world_settings_command_tests_file

#endif
