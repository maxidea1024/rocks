#include "../../EditorBackend/Tests/PlacedPrefabTestSupport.h"
#include "../Private/Outliner/OutlinerFolderActions.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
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

// Outliner 폴더 동작 시험이다(Docs/Design/RocksStrata 46.7절): 만들기는 문서 선택까지 한 기록이고,
// 지우기와 복제는 고른 Actor와 폴더를 한 기록으로 하며, 맨 위로 떼기만 하면 Detach이고, 끌어 놓기
// 판정과 Move To 후보(경로 순·옮기는 것과 하위 제외·거르기)를 본다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace outliner_folder_actions_tests_file {

using editor::ActorFolderMoveIssue;
using editor::ActorFolders;
using editor::ActorFolderTree;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::LevelDuplicationOutcome;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::OutlinerFolderActions;
using editor::OutlinerFolderCandidate;
using editor::OutlinerFolderDropCheck;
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
        desc.name = "OutlinerFolderActions";
        desc.context = {0x4F55544C46ull, 1u};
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

    uint64 Revision() const noexcept {
        return document->Revision();
    }

    CommandHeader Header() const noexcept {
        CommandHeader header;
        header.document = document->Id();
        return header;
    }

    // label을 가진 Actor를 Spawn하고(기록 없이) root가 참이면 루트 SceneComponent를 둔다.
    ObjectHandle Spawn(StringView label, bool root = true) noexcept {
        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto named =
            world->With<Actor>(actor, [&](Actor& value) noexcept { return value.SetLabel(label); });
        if (!named) {
            return {};
        }

        if (root) {
            auto added = world->AddComponent<SceneComponent>(actor);
            if (!added) {
                return {};
            }

            auto set = world->With<Actor>(actor, [&](Actor& value) noexcept {
                return value.SetRootComponent(added.Value());
            });
            if (!set) {
                return {};
            }
        }

        return actor;
    }

    Guid FolderOf(ObjectHandle actor) noexcept {
        auto folder =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        return folder ? folder.Value() : Guid{};
    }

    // 고른 것을 넣은 폴더를 만든다(실패면 영).
    Guid Create(Span<const ObjectHandle> actors = {}, Span<const Guid> folders = {}) noexcept {
        Guid created;
        return OutlinerFolderActions::Create(Target(), Revision(), actors, folders, created)
                       .IsSuccess()
                   ? created
                   : Guid{};
    }

    Guid CreateInside(const Guid& parent) noexcept {
        Guid created;
        return OutlinerFolderActions::CreateInside(Target(), Revision(), parent, created)
                       .IsSuccess()
                   ? created
                   : Guid{};
    }

    bool Rename(const Guid& folder, StringView text) noexcept {
        return OutlinerFolderActions::Rename(Target(), Revision(), folder, text).IsSuccess();
    }

    bool Select(Span<const ObjectHandle> actors) noexcept {
        return OutlinerActions::Select(Target(), actors).IsSuccess();
    }

    // 지금 레벨의 폴더다.
    bool Read(ActorFolderTree& tree) noexcept {
        return tree.Read(*world, {}).IsOk();
    }

    StringView NextUndo() const noexcept {
        return document->History().NextUndoTitle();
    }

    usize Undos() const noexcept {
        return document->History().UndoCount();
    }

    bool Undo() noexcept {
        return commands.Undo(Header()).IsSuccess();
    }

    ObjectHandle ParentOf(ObjectHandle actor) noexcept {
        return editor::AttachParentActor(*world, actor);
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world->IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    }

    bool IsAlive(ObjectHandle actor) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), actor);
        return state && state.Value() == ObjectLifecycle::Alive && !world->IsPendingDestroy(actor);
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

TEST(OutlinerFolderActions_CreateClearsSelectionInOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn("First");
    const ObjectHandle second = fixture.Spawn("Second");
    REQUIRE(!first.IsNull() && !second.IsNull());
    const ObjectHandle only[] = {first};
    REQUIRE(fixture.Select(only));
    const usize before = fixture.Undos();

    const Guid folder = fixture.Create(only);
    REQUIRE(folder != Guid{});
    CHECK(fixture.FolderOf(first) == folder);
    CHECK(fixture.FolderOf(second) == Guid{});
    CHECK(fixture.document->Selection().Count() == 0u);
    CHECK(fixture.Undos() == before + 1);
    CHECK(fixture.NextUndo() == ActorFolders::CreateTitle);
    // 되돌리면 선택도 돌아온다.
    REQUIRE(fixture.Undo());
    CHECK(fixture.FolderOf(first) == Guid{});
    CHECK(fixture.document->Selection().Contains(first));
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());

    // 고른 것이 모두 한 폴더 안이면 그 안에 만든다(공통 폴더).
    const Guid inner = fixture.Create(only);
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    REQUIRE(tree.Find(inner) != nullptr);
    CHECK(tree.Find(inner)->parent == folder);
    CHECK(fixture.FolderOf(first) == inner);

    // Create Subfolder는 비어 있다. 없는 부모·낡은 revision은 거부하고 기록이 없다.
    const Guid sub = fixture.CreateInside(folder);
    REQUIRE(fixture.Read(tree));
    REQUIRE(tree.Find(sub) != nullptr);
    CHECK(tree.Find(sub)->parent == folder);
    const usize steps = fixture.Undos();
    CHECK(fixture.CreateInside(Guid{9, 9}) == Guid{});
    Guid created{1, 1};
    CHECK(OutlinerFolderActions::Create(fixture.Target(), fixture.Revision() - 1, only, {}, created)
              .status == CommandStatus::Conflict);
    CHECK(created == Guid{});
    CHECK(!OutlinerFolderActions::Create({}, 0, only, {}, created).IsSuccess());
    CHECK(!OutlinerFolderActions::CreateInside({}, 0, folder, created).IsSuccess());
    CHECK(fixture.Undos() == steps);
}

TEST(OutlinerFolderActions_DeleteIsOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle inside = fixture.Spawn("Inside");
    const ObjectHandle loose = fixture.Spawn("Loose");
    REQUIRE(!inside.IsNull() && !loose.IsNull());
    const ObjectHandle inFolder[] = {inside};
    const ObjectHandle selected[] = {loose};
    const Guid folder = fixture.Create(inFolder);
    REQUIRE(folder != Guid{});
    const Guid folders[] = {folder};

    // 고른 Actor와 폴더를 함께 지운다. 폴더 안의 고르지 않은 Actor는 맨 위에 남는다.
    REQUIRE(fixture.Select(selected));
    const usize before = fixture.Undos();
    REQUIRE(
        OutlinerFolderActions::Delete(fixture.Target(), fixture.Revision(), folders).IsSuccess());
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Folders().IsEmpty());
    CHECK(!fixture.IsAlive(loose));
    CHECK(fixture.IsAlive(inside));
    CHECK(fixture.FolderOf(inside) == Guid{});
    CHECK(fixture.Undos() == before + 1);
    CHECK(fixture.NextUndo() == OutlinerFolderActions::DeleteTitle);
    REQUIRE(fixture.Undo());
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Find(folder) != nullptr);
    CHECK(fixture.FolderOf(inside) == folder);

    // 고른 Actor가 없으면 폴더만 지운다.
    REQUIRE(fixture.Select({}));
    REQUIRE(
        OutlinerFolderActions::Delete(fixture.Target(), fixture.Revision(), folders).IsSuccess());
    CHECK(fixture.NextUndo() == ActorFolders::DeleteTitle);
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Folders().IsEmpty());
    // 이미 없는 폴더다.
    CHECK(
        !OutlinerFolderActions::Delete(fixture.Target(), fixture.Revision(), folders).IsSuccess());
}

// 레벨 스크립트가 섞인 선택은 폴더만 지우지 않고 전체를 거부한다. 스크립트의 줄이 검색에 빠져
// 있어도 문서에는 골라져 있다.
TEST(OutlinerFolderActions_DeleteRefusesALevelScript) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle loose = fixture.Spawn("Loose");
    const Guid folder = fixture.CreateInside({});
    auto script = fixture.world->SetLevelScript(fixture.world->PersistentLevel(),
                                                ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(!loose.IsNull() && folder != Guid{} && script);
    const Guid folders[] = {folder};
    const ObjectHandle selected[] = {loose, script.Value()};
    REQUIRE(fixture.Select(selected));
    const usize before = fixture.Undos();
    const editor::CommandResult refused =
        OutlinerFolderActions::Delete(fixture.Target(), fixture.Revision(), folders);
    CHECK(refused.status == CommandStatus::Rejected &&
          refused.issue == CommandIssue::InvalidTarget);
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Find(folder) != nullptr && fixture.IsAlive(loose) && fixture.Undos() == before);
}

// Actor와 폴더를 기록 하나로 복제한다. 고른 폴더에 든 사본은 새 폴더로 가고 사본을 고른다.
TEST(OutlinerFolderActions_DuplicateIsOneStep) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle inside = fixture.Spawn("Inside");
    const ObjectHandle loose = fixture.Spawn("Loose");
    const ObjectHandle inFolder[] = {inside};
    const Guid folder = fixture.Create(inFolder);
    REQUIRE(folder != Guid{});
    const Guid folders[] = {folder};
    const ObjectHandle actors[] = {inside, loose};
    REQUIRE(fixture.Select(actors));

    const usize before = fixture.Undos();
    LevelDuplicationOutcome outcome(fixture.allocator);
    Array<Guid> created(fixture.allocator);
    REQUIRE(OutlinerFolderActions::Duplicate(fixture.Target(), fixture.Revision(), folders, actors,
                                             Vec3d(10.0, 10.0, 0.0), "Duplicate Actors", outcome,
                                             created)
                .IsSuccess());
    REQUIRE(outcome.copies.Size() == 2 && created.Size() == 1);
    CHECK(outcome.refused.IsEmpty() && outcome.sources.Size() == 2);
    CHECK(created[0] != folder);
    CHECK(fixture.FolderOf(outcome.copies[0]) == created[0]);
    CHECK(fixture.FolderOf(outcome.copies[1]) == Guid{});
    CHECK(fixture.FolderOf(inside) == folder);
    CHECK(fixture.Undos() == before + 1 && fixture.NextUndo() == "Duplicate Actors");
    CHECK(fixture.document->Selection().Count() == 2);
    CHECK(fixture.document->Selection().Contains(outcome.copies[0]) &&
          fixture.document->Selection().Contains(outcome.copies[1]));

    REQUIRE(fixture.Undo());
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Folders().Size() == 1);
    CHECK(!fixture.IsAlive(outcome.copies[0]) && !fixture.IsAlive(outcome.copies[1]));
    CHECK(fixture.document->Selection().Contains(inside) &&
          fixture.document->Selection().Contains(loose));
}

// Actor가 없거나 모두 복제할 수 없으면 폴더만 복제하고 문서 선택을 비운다.
TEST(OutlinerFolderActions_DuplicateFoldersOnly) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid folder = fixture.CreateInside({});
    REQUIRE(folder != Guid{});
    const Guid folders[] = {folder};
    LevelDuplicationOutcome outcome(fixture.allocator);
    Array<Guid> created(fixture.allocator);
    const auto duplicate = [&](Span<const Guid> sources, Span<const ObjectHandle> actors) noexcept {
        return OutlinerFolderActions::Duplicate(fixture.Target(), fixture.Revision(), sources,
                                                actors, Vec3d(), ActorFolders::DuplicateTitle,
                                                outcome, created);
    };
    const usize before = fixture.Undos();
    REQUIRE(duplicate(folders, {}).IsSuccess());
    REQUIRE(created.Size() == 1);
    CHECK(outcome.copies.IsEmpty() && outcome.refused.IsEmpty());
    CHECK(fixture.Undos() == before + 1 && fixture.NextUndo() == ActorFolders::DuplicateTitle);

    // 레벨 설정 Actor는 복제할 수 없다.
    const ObjectHandle settings[] = {fixture.world->WorldSettingsActor()};
    REQUIRE(!settings[0].IsNull() && fixture.Select(settings));
    const usize refusedBefore = fixture.Undos();
    REQUIRE(duplicate(folders, settings).IsSuccess());
    CHECK(outcome.copies.IsEmpty() && outcome.refused.Size() == 1 && created.Size() == 1);
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.Undos() == refusedBefore + 1);
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    CHECK(tree.Folders().Size() == 3);
}

// 폴더를 복제하지 못하면 Actor의 사본도 남지 않는다.
TEST(OutlinerFolderActions_DuplicateFailureKeepsNothing) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn("Box");
    const ObjectHandle actors[] = {actor};
    REQUIRE(fixture.Select(actors));
    const usize before = fixture.Undos();
    const uint64 revision = fixture.Revision();
    const usize count = fixture.ActorCount();
    LevelDuplicationOutcome outcome(fixture.allocator);
    Array<Guid> created(fixture.allocator);
    const Guid missing[] = {Guid{8, 8}};
    const auto duplicate = [&](const OutlinerEditTarget& target, uint64 at,
                               Span<const Guid> folders) noexcept {
        return OutlinerFolderActions::Duplicate(target, at, folders, actors, Vec3d(),
                                                "Duplicate Actors", outcome, created);
    };
    CHECK(duplicate(fixture.Target(), revision, missing).issue == CommandIssue::InvalidTarget);
    CHECK(outcome.copies.IsEmpty() && outcome.sources.IsEmpty() && created.IsEmpty());
    CHECK(fixture.Undos() == before);
    CHECK(fixture.document->Selection().Count() == 1 &&
          fixture.document->Selection().Contains(actor));
    CHECK(fixture.ActorCount() == count);

    CHECK(duplicate(fixture.Target(), fixture.Revision(), {}).issue == CommandIssue::NoTargets);
    const Guid folder = fixture.CreateInside({});
    const Guid folders[] = {folder};
    CHECK(duplicate(fixture.Target(), fixture.Revision() + 5, folders).status ==
          CommandStatus::Conflict);
    CHECK(duplicate({}, 0, folders).issue == CommandIssue::UnknownDocument);
}

TEST(OutlinerFolderActions_MoveToRootDetaches) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn("Parent");
    const ObjectHandle child = fixture.Spawn("Child");
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const ObjectHandle actors[] = {child};
    REQUIRE(
        OutlinerActions::Attach(fixture.Target(), fixture.Revision(), actors, parent).IsSuccess());

    // 폴더에 들지 않은 부착 Actor를 맨 위로 옮기면 떼기 기록이다.
    REQUIRE(OutlinerFolderActions::MoveTo(fixture.Target(), fixture.Revision(), {}, actors, {})
                .IsSuccess());
    CHECK(fixture.ParentOf(child).IsNull());
    CHECK(fixture.NextUndo() == OutlinerActions::DetachTitle);

    // 폴더로 옮기면 폴더 기록이고, 폴더에서 맨 위로도 폴더 기록이다.
    const Guid folder = fixture.CreateInside({});
    REQUIRE(folder != Guid{});
    REQUIRE(OutlinerFolderActions::MoveTo(fixture.Target(), fixture.Revision(), folder, actors, {})
                .IsSuccess());
    CHECK(fixture.FolderOf(child) == folder);
    CHECK(fixture.NextUndo() == ActorFolders::MoveTitle);
    REQUIRE(OutlinerFolderActions::MoveTo(fixture.Target(), fixture.Revision(), {}, actors, {})
                .IsSuccess());
    CHECK(fixture.FolderOf(child) == Guid{});
    CHECK(fixture.NextUndo() == ActorFolders::MoveTitle);
}

TEST(OutlinerFolderActions_DropChecks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle inside = fixture.Spawn("Inside");
    const ObjectHandle loose = fixture.Spawn("Loose");
    REQUIRE(!inside.IsNull() && !loose.IsNull());
    const ObjectHandle inFolder[] = {inside};
    const Guid props = fixture.Create(inFolder);
    const Guid small = fixture.CreateInside(props);
    const Guid other = fixture.CreateInside({});
    REQUIRE(fixture.Rename(props, "Props") && fixture.Rename(small, "Small") &&
            fixture.Rename(other, "SMALL"));
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    World& world = *fixture.world;
    const auto check = [&](const Guid& to, Span<const ObjectHandle> actors,
                           Span<const Guid> folders) noexcept {
        return OutlinerFolderActions::CheckDrop(fixture.allocator, world, tree, to, actors,
                                                folders);
    };
    const ObjectHandle both[] = {inside, loose};
    const Guid propsOnly[] = {props};
    const Guid smallOnly[] = {small};
    const Guid otherOnly[] = {other};
    const Guid mixed[] = {small, other};

    // 옮길 것이 하나라도 있으면 된다.
    CHECK(check(props, both, {}).Allowed());
    CHECK(check({}, {}, smallOnly).issue == ActorFolderMoveIssue::NameExists);
    CHECK(check({}, inFolder, {}).Allowed());

    // 모두 이미 그 자리면 첫 항목이다.
    const OutlinerFolderDropCheck there = check(props, inFolder, {});
    CHECK(there.issue == ActorFolderMoveIssue::AlreadyThere);
    CHECK(!there.isFolder && there.subject == 0u);
    CHECK(check({}, {}, propsOnly).issue == ActorFolderMoveIssue::AlreadyThere);
    CHECK(check({}, {}, propsOnly).isFolder);

    // 자기 안·같은 이름(대소문자 무시)은 그 폴더가 까닭이다.
    CHECK(check(small, {}, propsOnly).issue == ActorFolderMoveIssue::IntoItself);
    CHECK(check(props, {}, propsOnly).issue == ActorFolderMoveIssue::IntoItself);
    CHECK(check(props, {}, otherOnly).issue == ActorFolderMoveIssue::NameExists);
    const OutlinerFolderDropCheck second = check(props, both, mixed);
    CHECK(second.issue == ActorFolderMoveIssue::NameExists);
    CHECK(second.isFolder && second.subject == 1u);

    // 레벨에 놓은 prefab 인스턴스가 섞이면 그 Actor가 까닭이다.
    {
        placed_prefab_test::PlacedPrefabMark mark(world);
        REQUIRE(mark.Place(loose));
        const OutlinerFolderDropCheck placed = check(other, both, {});
        CHECK(placed.issue == ActorFolderMoveIssue::PlacedPrefab);
        CHECK(!placed.isFolder && placed.subject == 1u);
        REQUIRE(mark.Release(loose));
    }

    // 없는 폴더·지운 Actor·빈 끌기다.
    CHECK(check(Guid{9, 9}, {}, smallOnly).issue == ActorFolderMoveIssue::UnknownFolder);
    CHECK(check(props, {}, {}).issue == ActorFolderMoveIssue::UnknownFolder);
    REQUIRE(world.DestroyActor(loose).IsOk());
    const OutlinerFolderDropCheck gone = check(props, both, {});
    CHECK(gone.issue == ActorFolderMoveIssue::UnknownFolder);
    CHECK(!gone.isFolder && gone.subject == 1u);
}

// 부모와 함께 고른 자손은 부모를 따른다: 판정도 옮기기도 부모만 본다.
TEST(OutlinerFolderActions_ChosenDescendantsFollowTheirParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle lamp = fixture.Spawn("Lamp");
    const ObjectHandle bulb = fixture.Spawn("Bulb");
    const ObjectHandle table = fixture.Spawn("Table");
    REQUIRE(!lamp.IsNull() && !bulb.IsNull() && !table.IsNull());
    const auto attach = [&](ObjectHandle child, ObjectHandle parent) noexcept {
        const auto rootOf = [&](ObjectHandle actor) noexcept {
            auto root = world.With<Actor>(
                actor, [](Actor& value) noexcept { return value.RootComponent(); });
            return root ? root.Value() : ObjectHandle{};
        };
        return fixture.structure.Attach(fixture.Header(), rootOf(child), rootOf(parent))
            .IsSuccess();
    };
    REQUIRE(attach(bulb, lamp));
    const ObjectHandle pair[] = {bulb, lamp};
    const auto check = [&](const Guid& to, Span<const ObjectHandle> actors,
                           Span<const Guid> folders) noexcept {
        ActorFolderTree tree(fixture.allocator);
        CHECK(fixture.Read(tree));
        return OutlinerFolderActions::CheckDrop(fixture.allocator, world, tree, to, actors,
                                                folders);
    };
    const auto move = [&](const Guid& to, Span<const ObjectHandle> actors,
                          Span<const Guid> folders) noexcept {
        return OutlinerFolderActions::MoveTo(fixture.Target(), fixture.Revision(), to, actors,
                                             folders)
            .IsSuccess();
    };

    // 맨 위의 부모와 그 자식을 맨 위로: 옮길 것이 없고 부착이 풀리지 않는다.
    const OutlinerFolderDropCheck atRoot = check({}, pair, {});
    CHECK(atRoot.issue == ActorFolderMoveIssue::AlreadyThere);
    CHECK(!atRoot.isFolder && atRoot.subject == 1u);
    const usize undos = fixture.Undos();
    CHECK(move({}, pair, {}));
    CHECK(fixture.ParentOf(bulb) == lamp);
    CHECK(fixture.Undos() == undos);

    // 다른 Actor에 붙은 부모까지 함께 고르면 부모만 떨어진다.
    REQUIRE(attach(lamp, table));
    CHECK(check({}, pair, {}).Allowed());
    CHECK(move({}, pair, {}));
    CHECK(fixture.ParentOf(lamp).IsNull());
    CHECK(fixture.ParentOf(bulb) == lamp);
    CHECK(fixture.Undos() == undos + 2);

    // 둘 다 이미 든 폴더로도 옮길 것이 없다.
    const Guid room = fixture.Create(pair);
    REQUIRE(room != Guid{});
    CHECK(fixture.FolderOf(bulb) == room);
    CHECK(check(room, pair, {}).issue == ActorFolderMoveIssue::AlreadyThere);

    // 폴더와 그 하위: 하위의 같은 이름은 보지 않는다(부모만 옮긴다).
    const Guid inner = fixture.CreateInside(room);
    const Guid target = fixture.CreateInside({});
    const Guid clash = fixture.CreateInside(target);
    REQUIRE(inner != Guid{} && target != Guid{} && clash != Guid{});
    REQUIRE(fixture.Rename(inner, "Shelf") && fixture.Rename(clash, "Shelf") &&
            fixture.Rename(room, "Room"));
    const Guid nested[] = {inner, room};
    CHECK(check(target, {}, nested).Allowed());
    const OutlinerFolderDropCheck same = check({}, {}, nested);
    CHECK(same.issue == ActorFolderMoveIssue::AlreadyThere);
    CHECK(same.isFolder && same.subject == 1u);
    CHECK(move(target, {}, nested));
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    REQUIRE(tree.Find(room) != nullptr && tree.Find(inner) != nullptr);
    CHECK(tree.Find(room)->parent == target);
    CHECK(tree.Find(inner)->parent == room);
    CHECK(tree.Find(inner)->label.View() == "Shelf");
}

// 현재 폴더가 있으면 놓은 Actor가 같은 기록으로 그 폴더에 들어간다(46.6절). 지운 폴더면 맨 위다.
TEST(OutlinerFolderActions_PlacedActorEntersTheCurrentFolder) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const auto place = [&]() noexcept {
        return OutlinerActions::PlaceActor(fixture.Target(), fixture.Revision(),
                                           ObjectTypeIdOf<Actor>(), "Actor", Vec3d{}, false);
    };
    const auto placed = place();
    REQUIRE(placed.IsSuccess());
    CHECK(fixture.FolderOf(placed.created) == Guid{});

    const Guid props = fixture.CreateInside({});
    REQUIRE(props != Guid{});
    REQUIRE(
        OutlinerFolderActions::SetCurrent(fixture.Target(), fixture.Revision(), props).IsSuccess());
    const usize undos = fixture.Undos();
    const auto inside = place();
    REQUIRE(inside.IsSuccess());
    CHECK(fixture.FolderOf(inside.created) == props);
    CHECK(fixture.document->Selection().Contains(inside.created));
    CHECK(fixture.Undos() == undos + 1);
    REQUIRE(fixture.Undo());
    CHECK(!fixture.IsAlive(inside.created));
    CHECK(fixture.document->CurrentFolder() == props);

    const Guid gone[] = {props};
    REQUIRE(OutlinerFolderActions::Delete(fixture.Target(), fixture.Revision(), gone).IsSuccess());
    const auto outside = place();
    REQUIRE(outside.IsSuccess());
    CHECK(fixture.FolderOf(outside.created) == Guid{});
}

TEST(OutlinerFolderActions_MoveCandidates) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid props = fixture.CreateInside({});
    const Guid small = fixture.CreateInside(props);
    const Guid lights = fixture.CreateInside({});
    REQUIRE(fixture.Rename(props, "Props") && fixture.Rename(small, "Small") &&
            fixture.Rename(lights, "lights"));
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    Array<OutlinerFolderCandidate> found(fixture.allocator);
    const auto list = [&](Span<const Guid> moved, StringView filter) noexcept {
        return OutlinerFolderActions::MoveCandidates(fixture.allocator, tree, moved, filter, found)
            .IsOk();
    };

    // 전체 경로이고 대소문자 무시 경로 순이다.
    REQUIRE(list({}, {}));
    REQUIRE(found.Size() == 3u);
    CHECK(found[0].id == lights);
    CHECK(found[0].path.View() == "lights");
    CHECK(found[1].path.View() == "Props");
    CHECK(found[2].id == small);
    CHECK(found[2].path.View() == "Props/Small");

    // 옮기는 폴더와 하위 폴더는 없다.
    const Guid moved[] = {props};
    REQUIRE(list(moved, {}));
    REQUIRE(found.Size() == 1u);
    CHECK(found[0].id == lights);

    // 거르기는 경로 전체를 본다.
    REQUIRE(list({}, "PROPS/s"));
    REQUIRE(found.Size() == 1u);
    CHECK(found[0].id == small);
    REQUIRE(list({}, "nothing"));
    CHECK(found.IsEmpty());
}

// 경로 속 숫자는 값이다(Docs/Design/Localization 5.11절 "이름 순서").
TEST(OutlinerFolderActions_MoveCandidatesSortNumbersByValue) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid tenth = fixture.CreateInside({});
    const Guid second = fixture.CreateInside({});
    const Guid lastPart = fixture.CreateInside(second);
    const Guid firstPart = fixture.CreateInside(second);
    REQUIRE(fixture.Rename(tenth, "Set10") && fixture.Rename(second, "Set2") &&
            fixture.Rename(lastPart, "Part10") && fixture.Rename(firstPart, "Part9"));
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(fixture.Read(tree));
    Array<OutlinerFolderCandidate> found(fixture.allocator);
    REQUIRE(OutlinerFolderActions::MoveCandidates(fixture.allocator, tree, {}, {}, found).IsOk());
    REQUIRE(found.Size() == 4u);
    CHECK(found[0].id == second);
    CHECK(found[1].id == firstPart);
    CHECK(found[2].id == lastPart);
    CHECK(found[3].id == tenth);
}

} // namespace outliner_folder_actions_tests_file

#endif
