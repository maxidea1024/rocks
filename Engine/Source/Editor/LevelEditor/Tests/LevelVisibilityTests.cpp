#include "../Private/Selection/LevelEditorCommands.h"
#include "../Private/Selection/LevelSelection.h"
#include "../Private/Selection/LevelVisibility.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocumentGate.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 보이기 명령 시험이다(Docs/Design/RocksStrata 44.4.2절 5): Toggle 판정·Hide의 선택 비움·
// Hierarchy의 자손·Show Only·Show All, 기록 하나와 undo, 켜짐 조건, 명령 셋 정의, 숨긴 Actor를 새로
// 고르지 않는 선택 명령.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_visibility_tests_file {

using editor::CommandIssue;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::LevelSelection;
using editor::LevelSelectionKind;
using editor::LevelVisibility;
using editor::LevelVisibilityKind;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 편집 World 하나와 그 문서·명령이다(소멸: 문서 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelVisibility";
        desc.context = {0x4C564C564953ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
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
        if (document && started) {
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

        started = true;
        return true;
    }

    OutlinerEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    // T Actor를 level에(비면 영구 Level) 루트 SceneComponent와 함께 Spawn한다(기록 없이).
    template <class T>
    ObjectHandle Spawn(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto spawned = world->SpawnActor<T>(params);
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added) {
            return {};
        }

        auto set = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        return set ? actor : ObjectHandle{};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        const ObjectHandle one[] = {child};
        return OutlinerActions::Attach(Target(), document->Revision(), one, parent).IsSuccess();
    }

    bool Select(Span<const ObjectHandle> actors) noexcept {
        return OutlinerActions::Select(Target(), actors).IsSuccess();
    }

    bool Hidden(ObjectHandle actor) const noexcept {
        return world->IsActorTemporarilyHiddenInEditor(actor);
    }

    bool Apply(LevelVisibilityKind kind) noexcept {
        return LevelVisibility::Apply(Target(), kind).IsSuccess();
    }

    bool CanApply(LevelVisibilityKind kind) noexcept {
        return LevelVisibility::CanApply(Target(), kind);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    bool registered = false;
    bool started = false;
};

} // namespace

TEST(LevelVisibility_ToggleShowsOnlyWhenAllHidden) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn<Actor>();
    const ObjectHandle second = fixture.Spawn<Actor>();
    const ObjectHandle both[] = {first, second};
    const ObjectHandle onlyFirst[] = {first};
    REQUIRE(fixture.structure.SetActorsHidden({.document = fixture.document->Id()}, onlyFirst, true)
                .IsSuccess());
    REQUIRE(fixture.Select(both));
    const usize before = fixture.document->History().UndoCount();

    // 하나라도 보이면 모두 숨긴다. 선택은 그대로다.
    REQUIRE(fixture.Apply(LevelVisibilityKind::ToggleSelected));
    CHECK(fixture.Hidden(first) && fixture.Hidden(second));
    CHECK(fixture.document->Selection().Count() == 2);
    CHECK(fixture.document->History().UndoCount() == before + 1);
    CHECK(fixture.document->History().NextUndoTitle() == "Toggle Selected Visibility");

    // 모두 숨었으면 모두 보인다.
    REQUIRE(fixture.Apply(LevelVisibilityKind::ToggleSelected));
    CHECK(!fixture.Hidden(first) && !fixture.Hidden(second));
}

TEST(LevelVisibility_HideClearsSelectionInOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn<Actor>();
    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    const usize before = fixture.document->History().UndoCount();

    REQUIRE(fixture.Apply(LevelVisibilityKind::HideSelected));
    CHECK(fixture.Hidden(actor));
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.document->History().UndoCount() == before + 1);

    REQUIRE(fixture.document->History().Undo());
    CHECK(!fixture.Hidden(actor));
    CHECK(fixture.document->Selection().Contains(actor));
}

TEST(LevelVisibility_HierarchyIncludesDescendants) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle root = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle grandchild = fixture.Spawn<Actor>();
    const ObjectHandle other = fixture.Spawn<Actor>();
    REQUIRE(fixture.Attach(child, root) && fixture.Attach(grandchild, child));
    const ObjectHandle one[] = {root};
    REQUIRE(fixture.Select(one));

    REQUIRE(fixture.Apply(LevelVisibilityKind::ToggleSelectedHierarchy));
    CHECK(fixture.Hidden(root) && fixture.Hidden(child) && fixture.Hidden(grandchild));
    CHECK(!fixture.Hidden(other));

    // 자손 하나만 숨어 있어도 Show Hierarchy는 켜지고 Show Selected는 꺼진다.
    REQUIRE(fixture.Apply(LevelVisibilityKind::ShowSelected));
    CHECK(!fixture.Hidden(root) && fixture.Hidden(child));
    CHECK(!fixture.CanApply(LevelVisibilityKind::ShowSelected));
    CHECK(fixture.CanApply(LevelVisibilityKind::ShowSelectedHierarchy));
    REQUIRE(fixture.Apply(LevelVisibilityKind::ShowSelectedHierarchy));
    CHECK(!fixture.Hidden(child) && !fixture.Hidden(grandchild));

    REQUIRE(fixture.Apply(LevelVisibilityKind::HideSelectedHierarchy));
    CHECK(fixture.Hidden(root) && fixture.Hidden(grandchild));
    CHECK(fixture.document->Selection().Count() == 0);
}

TEST(LevelVisibility_ShowOnlyAndShowAll) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    // Actor가 없으면 바뀌는 것 없이 성공이다.
    const usize empty = fixture.document->History().UndoCount();
    CHECK(fixture.Apply(LevelVisibilityKind::ShowAll));
    CHECK(fixture.document->History().UndoCount() == empty);

    const ObjectHandle first = fixture.Spawn<Actor>();
    const ObjectHandle second = fixture.Spawn<Actor>();
    const ObjectHandle third = fixture.Spawn<Actor>();
    const ObjectHandle one[] = {second};
    REQUIRE(fixture.structure.SetActorsHidden({.document = fixture.document->Id()}, one, true)
                .IsSuccess());
    REQUIRE(fixture.Select(one));
    const usize before = fixture.document->History().UndoCount();
    REQUIRE(fixture.Apply(LevelVisibilityKind::ShowOnlySelected));
    CHECK(fixture.Hidden(first) && !fixture.Hidden(second) && fixture.Hidden(third));
    CHECK(fixture.document->History().UndoCount() == before + 1);

    REQUIRE(fixture.Apply(LevelVisibilityKind::ShowAll));
    CHECK(!fixture.Hidden(first) && !fixture.Hidden(second) && !fixture.Hidden(third));
    CHECK(fixture.document->History().UndoCount() == before + 2);

    // 이미 모두 보이면 기록하지 않는다.
    REQUIRE(fixture.Apply(LevelVisibilityKind::ShowAll));
    CHECK(fixture.document->History().UndoCount() == before + 2);
}

TEST(LevelVisibility_CanApplyAndRejections) {
    Fixture fixture;
    CHECK(!LevelVisibility::CanApply(OutlinerEditTarget{}, LevelVisibilityKind::ShowAll));
    CHECK(LevelVisibility::Apply(OutlinerEditTarget{}, LevelVisibilityKind::ShowAll).issue ==
          CommandIssue::UnknownDocument);
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn<Actor>();
    CHECK(fixture.CanApply(LevelVisibilityKind::ShowAll));
    CHECK(!fixture.CanApply(LevelVisibilityKind::ToggleSelected));
    CHECK(!fixture.CanApply(LevelVisibilityKind::ShowOnlySelected));
    CHECK(!fixture.CanApply(LevelVisibilityKind::HideSelected));
    const auto refused =
        LevelVisibility::Apply(fixture.Target(), LevelVisibilityKind::ToggleSelected);
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::NoTargets);

    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    CHECK(fixture.CanApply(LevelVisibilityKind::HideSelected));
    CHECK(!fixture.CanApply(LevelVisibilityKind::ShowSelected));
    CHECK(fixture.CanApply(LevelVisibilityKind::ToggleSelectedHierarchy));
}

// 문이 있는 문서(도는 게임의 World — 54장 STD373)는 보이기와 지우기를 받지 않고 고르기는 받는다.
TEST(LevelVisibility_GameWorldKeepsItsStructure) {
    class OpenGate final : public editor::EditDocumentGate {
    public:
        Result<void> Enter() noexcept override {
            return Result<void>::Success();
        }

        void Leave() noexcept override {
        }
    };

    OpenGate gate;
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle one[] = {fixture.Spawn<Actor>()};
    REQUIRE(fixture.Select(one));
    CHECK(fixture.Target().AllowsStructure());
    CHECK(LevelSelection::CanDelete(fixture.Target()));

    fixture.document->SetGate(&gate);
    CHECK(!fixture.Target().AllowsStructure());
    CHECK(!LevelSelection::CanDelete(fixture.Target()));
    CHECK(!fixture.CanApply(LevelVisibilityKind::HideSelected));
    CHECK(!fixture.CanApply(LevelVisibilityKind::ShowAll));
    CHECK(!fixture.Apply(LevelVisibilityKind::HideSelected));
    CHECK(!fixture.Hidden(one[0]));
    CHECK(OutlinerActions::Delete(fixture.Target(), fixture.document->Revision(), one).issue ==
          CommandIssue::UnsupportedDocument);
    CHECK(fixture.Select({}));
    CHECK(fixture.document->Selection().Count() == 0);
    fixture.document->SetGate(nullptr);
}

// 숨긴 Actor는 All·Invert·SameClass가 새로 고르지 않고, 이미 고른 것은 남긴다(UE).
TEST(LevelVisibility_SelectionSkipsHiddenActors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle shown = fixture.Spawn<Actor>();
    const ObjectHandle hidden = fixture.Spawn<Actor>();
    const ObjectHandle hiddenSelected = fixture.Spawn<Actor>();
    const ObjectHandle away[] = {hidden, hiddenSelected};
    REQUIRE(fixture.structure.SetActorsHidden({.document = fixture.document->Id()}, away, true)
                .IsSuccess());

    const ObjectHandle chosen[] = {hiddenSelected};
    const LevelSelectionKind kinds[] = {LevelSelectionKind::All, LevelSelectionKind::Invert,
                                        LevelSelectionKind::SameClass};
    for (const LevelSelectionKind kind : kinds) {
        Array<ObjectHandle> out(fixture.allocator);
        REQUIRE(LevelSelection::Collect(*fixture.world, {}, kind, chosen, out));
        CHECK(out.Size() == 2);
        CHECK(out.Contains(shown) && out.Contains(hiddenSelected) && !out.Contains(hidden));
    }
}

TEST(LevelEditorCommands_DefinesVisibilityCommands) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineLevelEditorCommands(set));
    for (const editor::LevelEditorVisibilityCommand& command :
         editor::LevelEditorVisibilityCommands) {
        CHECK(set.Find(command.id) != nullptr);
    }

    const ui::CommandInfo* toggle =
        set.Find(editor::LevelEditorToggleSelectedHierarchyVisibilityCommand);
    REQUIRE(toggle != nullptr);
    CHECK(toggle->defaults.primary.key == input::Key::H && !toggle->defaults.primary.shift);
    const ui::CommandInfo* show = set.Find(editor::LevelEditorShowSelectedHierarchyCommand);
    REQUIRE(show != nullptr);
    CHECK(show->defaults.primary.key == input::Key::H && show->defaults.primary.shift);
    const ui::CommandInfo* all = set.Find(editor::LevelEditorShowAllCommand);
    REQUIRE(all != nullptr);
    CHECK(all->label.SourcePattern() == "Show All");
    CHECK(all->defaults.primary.key == input::Key::H && all->defaults.primary.control);
}

} // namespace level_visibility_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
