#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// Actor 임시 숨김 명령 시험이다(Docs/Design/RocksStrata 44.4.2절 3 — UD2a): 기록 하나, 문서
// revision 그대로, undo·redo, 바뀐 것만, 없는 Actor 건너뜀, 중첩 범위, 거부.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_visibility_command_tests_file {

using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditDocuments;
using editor::WorldCommands;
using editor::WorldDocument;

constexpr double VisibilityFrameSeconds = 1.0 / 60.0;

// 편집 World 하나와 그 문서·명령이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "WorldVisibilityCommands";
        desc.context = {0x57564953ull, 1};
        desc.timeStep = {VisibilityFrameSeconds, 0.25, 8};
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
        header.document = document->Id();
        return header;
    }

    ObjectHandle Spawn() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    bool Hidden(ObjectHandle actor) const noexcept {
        return world->IsActorTemporarilyHiddenInEditor(actor);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    WorldCommands commands;
};

// 숨기기는 기록 하나이고 문서 revision이 오르지 않는다. undo·redo가 바뀐 Actor만 옮긴다(이미
// 숨어 있던 Actor는 undo 뒤에도 숨어 있다).
TEST(WorldCommands_SetActorsHiddenRecordsOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    REQUIRE(!first.IsNull() && !second.IsNull());
    auto& history = fixture.document->History();
    const uint64 revision = fixture.document->Revision();
    const usize undoBefore = history.UndoCount();

    const ObjectHandle onlyFirst[] = {first};
    const CommandResult hidden =
        fixture.commands.SetActorsHidden(fixture.Header(), onlyFirst, true);
    REQUIRE(hidden.IsSuccess());
    CHECK(fixture.Hidden(first) && !fixture.Hidden(second));
    CHECK(history.UndoCount() == undoBefore + 1);
    CHECK(fixture.document->Revision() == revision && hidden.revision == revision);
    CHECK(fixture.document->VisibilityRevision() == 1);

    // 중복은 한 번만 쓰고, 이미 숨은 first는 이 기록에 들지 않는다.
    const ObjectHandle mixed[] = {first, second, second};
    REQUIRE(fixture.commands.SetActorsHidden(fixture.Header(), mixed, true).IsSuccess());
    CHECK(fixture.Hidden(first) && fixture.Hidden(second));
    CHECK(history.UndoCount() == undoBefore + 2);

    REQUIRE(history.Undo());
    CHECK(fixture.Hidden(first) && !fixture.Hidden(second));
    REQUIRE(history.Undo());
    CHECK(!fixture.Hidden(first) && !fixture.Hidden(second));
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    CHECK(fixture.Hidden(first) && fixture.Hidden(second));
    CHECK(fixture.document->Revision() == revision);
    CHECK(fixture.document->VisibilityRevision() == 6);
}

// 숨김 통지 수를 센다.
struct VisibilityCounter final : editor::DocumentListener {
    void OnRevisionChanged(const editor::EditDocument&, uint64) noexcept override {
        ++revisions;
    }

    void OnVisibilityChanged(const editor::EditDocument&) noexcept override {
        ++changes;
    }

    void OnActorListChanged(const editor::EditDocument&) noexcept override {
        ++lists;
    }

    uint32 revisions = 0;
    uint32 changes = 0;
    uint32 lists = 0;
};

// 명령·undo·redo마다 OnVisibilityChanged가 한 번이고 revision 통지는 없다.
TEST(WorldCommands_SetActorsHiddenNotifiesListeners) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    VisibilityCounter counter;
    REQUIRE(fixture.document->AddListener(counter));
    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.commands.SetActorsHidden(fixture.Header(), one, true).IsSuccess());
    CHECK(counter.changes == 1);
    REQUIRE(fixture.commands.SetActorsHidden(fixture.Header(), one, true).IsSuccess());
    CHECK(counter.changes == 1);
    REQUIRE(fixture.document->History().Undo());
    CHECK(counter.changes == 2);
    REQUIRE(fixture.document->History().Redo());
    CHECK(counter.changes == 3 && counter.revisions == 0);
    fixture.document->RemoveListener(counter);
}

// 목록에서 빠진 Actor와 그 Component는 선택에서 기록 없이 빠지고 다시 고를 수 없다. 알림은 값이
// 바뀐 뒤 한 번이다.
TEST(WorldDocument_UnlistedActorsLeaveTheSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle kept = fixture.Spawn();
    const ObjectHandle dropped = fixture.Spawn();
    REQUIRE(!kept.IsNull() && !dropped.IsNull());
    auto part = fixture.world->AddComponent<SceneComponent>(dropped);
    REQUIRE(part);
    VisibilityCounter counter;
    REQUIRE(fixture.document->AddListener(counter));
    editor::SelectionSet& selection = fixture.document->Selection();
    const ObjectHandle all[] = {kept, dropped, part.Value()};
    REQUIRE(selection.Apply({editor::SelectionMode::Replace, all}));
    REQUIRE(selection.Elements().Size() == 3);
    const usize undoBefore = fixture.document->History().UndoCount();
    REQUIRE(fixture.world->With<Actor>(
        dropped, [](Actor& actor) noexcept { actor.SetListedInOutliner(false); }));
    fixture.document->SyncActorList();
    fixture.document->SyncActorList();
    CHECK(counter.lists == 1 && counter.revisions == 0 && counter.changes == 0);
    REQUIRE(selection.Elements().Size() == 1);
    CHECK(selection.Elements()[0] == kept);
    CHECK(fixture.document->History().UndoCount() == undoBefore);
    CHECK(!fixture.document->IsSelectable(dropped) &&
          !fixture.document->IsSelectable(part.Value()));
    fixture.document->RemoveListener(counter);
}

// 하나도 바뀌지 않으면 기록 없이 성공이다. Actor가 아닌 대상은 그 색인으로 거부하고 아무것도
// 바꾸지 않는다.
TEST(WorldCommands_SetActorsHiddenRejectsAndSkips) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn();
    REQUIRE(!actor.IsNull());
    auto part = fixture.world->AddComponent<SceneComponent>(actor);
    REQUIRE(part);
    const usize undoBefore = fixture.document->History().UndoCount();

    const ObjectHandle visible[] = {actor};
    CHECK(fixture.commands.SetActorsHidden(fixture.Header(), visible, false).IsSuccess());
    CHECK(fixture.document->History().UndoCount() == undoBefore);
    CHECK(fixture.document->VisibilityRevision() == 0);

    const ObjectHandle wrong[] = {actor, part.Value()};
    const CommandResult refused = fixture.commands.SetActorsHidden(fixture.Header(), wrong, true);
    CHECK(refused.status == CommandStatus::Rejected &&
          refused.issue == CommandIssue::InvalidTarget && refused.targetIndex == 1);
    CHECK(!fixture.Hidden(actor));
    CHECK(fixture.document->History().UndoCount() == undoBefore);
}

// 열린 Transaction 안의 여러 명령은 기록 하나다(끌어 칠하기). 지운 Actor는 적용할 때 건너뛰고,
// 되살린 Actor는 숨김이 그대로다.
TEST(WorldCommands_SetActorsHiddenNestsAndSurvivesDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    REQUIRE(!first.IsNull() && !second.IsNull());
    auto& history = fixture.document->History();
    const usize undoBefore = history.UndoCount();
    const ObjectHandle firstOnly[] = {first};
    const ObjectHandle secondOnly[] = {second};

    auto begun = history.Begin("Paint Visibility");
    REQUIRE(begun);
    CHECK(fixture.commands.SetActorsHidden(fixture.Header(), firstOnly, true).IsSuccess());
    CHECK(fixture.commands.SetActorsHidden(fixture.Header(), secondOnly, true).IsSuccess());
    REQUIRE(history.End(begun.Value()));
    CHECK(history.UndoCount() == undoBefore + 1);
    REQUIRE(history.Undo());
    CHECK(!fixture.Hidden(first) && !fixture.Hidden(second));
    REQUIRE(history.Redo());

    REQUIRE(fixture.commands.DestroyObjects(fixture.Header(), firstOnly).IsSuccess());
    CHECK(!fixture.Hidden(first) && fixture.Hidden(second));
    REQUIRE(history.Undo());
    CHECK(fixture.Hidden(first) && fixture.Hidden(second));
    REQUIRE(history.Undo());
    CHECK(!fixture.Hidden(first) && !fixture.Hidden(second));
}

} // namespace world_visibility_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
