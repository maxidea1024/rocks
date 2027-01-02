#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Level.generated.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// Actor 폴더 명령 시험이다(Docs/Design/RocksStrata 46.7절): 이름 번호·이름 거부, 고른 것을 넣어
// 만들기, 옮기기 판정과 번호 올리기, 지우면 부모로, 부착과 폴더, 되돌리기 하나, 잘못된 데이터.
// 폴더 복제는 61.6절이다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace actor_folder_tests_file {

using editor::ActorFolderMoveIssue;
using editor::ActorFolderNameIssue;
using editor::ActorFolders;
using editor::ActorFolderTarget;
using editor::ActorFolderTree;
using editor::AttachParentActor;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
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
        desc.name = "ActorFolders";
        desc.context = {0x41464F4C44ull, 1u};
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

    ActorFolderTarget Target() noexcept {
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

    ObjectHandle RootOf(ObjectHandle actor) noexcept {
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return structure.Attach({.document = document->Id()}, RootOf(child), RootOf(parent))
            .IsSuccess();
    }

    Guid FolderOf(ObjectHandle actor) noexcept {
        auto folder =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        return folder ? folder.Value() : Guid{};
    }

    // parent 안에 folders·actors를 넣어 만든 폴더 id다(실패면 영).
    Guid Create(const Guid& parent = {}, Span<const ObjectHandle> actors = {},
                Span<const Guid> folders = {}) noexcept {
        Guid created;
        return ActorFolders::Create(Target(), document->Revision(), parent, actors, folders,
                                    created)
                       .IsSuccess()
                   ? created
                   : Guid{};
    }

    bool Rename(const Guid& folder, StringView text) noexcept {
        return ActorFolders::Rename(Target(), document->Revision(), folder, text).IsSuccess();
    }

    CommandResult MoveTo(const Guid& parent, Span<const ObjectHandle> actors,
                         Span<const Guid> folders) noexcept {
        return ActorFolders::MoveTo(Target(), document->Revision(), parent, actors, folders);
    }

    CommandResult Duplicate(Span<const Guid> folders, Span<const ObjectHandle> copies,
                            Array<Guid>& created) noexcept {
        return ActorFolders::Duplicate(Target(), document->Revision(), folders, copies, created);
    }

    // actors를 제자리에 복제한다(copies는 actors와 같은 차례).
    bool Copy(Span<const ObjectHandle> actors, Array<ObjectHandle>& copies) noexcept {
        return structure.DuplicateActors({.document = document->Id()}, actors, {}, false, copies)
            .IsSuccess();
    }

    // 지금 저장된 폴더의 이름이 label이고 부모가 parent인지다.
    bool Is(const Guid& folder, StringView label, const Guid& parent) noexcept {
        ActorFolderTree tree(allocator);
        if (!tree.Read(*world, {})) {
            return false;
        }

        const LevelFolder* found = tree.Find(folder);
        return found != nullptr && found->label.View() == label && found->parent == parent;
    }

    usize FolderCount() noexcept {
        ActorFolderTree tree(allocator);
        return tree.Read(*world, {}) ? tree.Folders().Size() : 0;
    }

    // 기록 없이 폴더를 바로 넣는다(잘못된 데이터 시험).
    bool Store(const Guid& id, StringView label, const Guid& parent) noexcept {
        return world
            ->With<Level>(world->PersistentLevel(),
                          [&](Level& level) noexcept { return level.AddFolder(id, label, parent); })
            .IsOk();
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

TEST(ActorFolders_CreateNumbersAndUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    const Guid first = fixture.Create();
    const Guid second = fixture.Create();
    REQUIRE(first != Guid{} && second != Guid{} && first != second);
    CHECK(fixture.Is(first, "NewFolder1", {}));
    CHECK(fixture.Is(second, "NewFolder2", {}));
    CHECK(history.UndoCount() == before + 2);
    CHECK(history.NextUndoTitle() == ActorFolders::CreateTitle);

    // 다른 부모에서는 1부터다.
    const Guid inner = fixture.Create(first);
    CHECK(fixture.Is(inner, "NewFolder1", first));

    REQUIRE(history.Undo());
    CHECK(fixture.FolderCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.FolderCount() == 1);
    // 비운 번호를 다시 쓴다.
    const Guid again = fixture.Create();
    CHECK(fixture.Is(again, "NewFolder2", {}));
    REQUIRE(history.Undo());
    REQUIRE(history.Redo());
    CHECK(fixture.Is(again, "NewFolder2", {}));

    // 없는 부모는 거부하고 아무것도 바꾸지 않는다.
    CHECK(fixture.Create(Guid{1, 2}) == Guid{});
    CHECK(fixture.FolderCount() == 2);
}

// ChildActorComponent가 만든 자식은 저장하지 않아 폴더가 없다. 기록에 들면 자식을 다시 만든 뒤의
// undo가 없어진 자식에 쓰려고 한다. 자식에 붙은 다른 Actor는 따라 옮긴다.
TEST(ActorFolders_ChildActorsAreNotRecorded) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto& history = fixture.document->History();
    const ObjectHandle actor = fixture.Spawn<Actor>();
    const ObjectHandle guest = fixture.Spawn<Actor>();
    auto mount = world.AddComponent<ChildActorComponent>(actor);
    REQUIRE(mount);
    REQUIRE(
        world.With<ChildActorComponent>(mount.Value(), [&](ChildActorComponent& value) noexcept {
            return value.AttachTo(fixture.RootOf(actor), AttachmentRules::KeepRelativeTransform());
        }));
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull());
    REQUIRE(world.With<SceneComponent>(fixture.RootOf(guest), [&](SceneComponent& value) noexcept {
        return value.AttachTo(fixture.RootOf(child), AttachmentRules::KeepRelativeTransform());
    }));

    const Guid folder = fixture.Create();
    REQUIRE(folder != Guid{});
    const ObjectHandle actors[] = {actor};
    REQUIRE(fixture.MoveTo(folder, actors, {}).IsSuccess());
    CHECK(fixture.FolderOf(actor) == folder && fixture.FolderOf(guest) == folder);
    CHECK(fixture.FolderOf(child) == Guid{});

    // 자식을 새로 만든 뒤에도 undo가 모두 되돌린다.
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.CreateChildActor();
    }));
    CHECK(!(world.ChildActorOf(mount.Value()) == child));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && undone.Value().structuralFailed == 0);
    CHECK(fixture.FolderOf(actor) == Guid{} && fixture.FolderOf(guest) == Guid{});
}

TEST(ActorFolders_CreateTakesTopmostSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle root = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle grandchild = fixture.Spawn<Actor>();
    const ObjectHandle outside = fixture.Spawn<Actor>();
    const ObjectHandle attached = fixture.Spawn<Actor>();
    REQUIRE(fixture.Attach(child, root) && fixture.Attach(grandchild, child) &&
            fixture.Attach(attached, outside));
    const Guid folder = fixture.Create();
    const Guid inner = fixture.Create(folder);
    auto& history = fixture.document->History();
    const usize before = history.UndoCount();

    // 부모와 자손을 함께 주어도 자손까지 같은 폴더이고 부착은 그대로다. 고르지 않은 부모에 붙은
    // Actor는 부모를 따라 남는다.
    const ObjectHandle actors[] = {grandchild, root, child, attached, root};
    const Guid folders[] = {inner, folder};
    const Guid made = fixture.Create({}, actors, folders);
    REQUIRE(made != Guid{});
    CHECK(fixture.FolderOf(root) == made && fixture.FolderOf(child) == made &&
          fixture.FolderOf(grandchild) == made);
    CHECK(AttachParentActor(*fixture.world, child) == root);
    CHECK(fixture.FolderOf(attached) == Guid{} && fixture.FolderOf(outside) == Guid{});
    CHECK(fixture.Is(folder, "NewFolder1", made));
    CHECK(fixture.Is(inner, "NewFolder1", folder));
    CHECK(history.UndoCount() == before + 1);

    REQUIRE(history.Undo());
    CHECK(fixture.FolderOf(root) == Guid{} && fixture.FolderOf(grandchild) == Guid{});
    CHECK(fixture.Is(folder, "NewFolder1", {}));
    CHECK(fixture.FolderCount() == 2);

    // 새 폴더의 조상을 새 폴더에 넣지 못한다.
    const Guid ancestor[] = {folder};
    CHECK(fixture.Create(inner, {}, ancestor) == Guid{});
    CHECK(fixture.FolderCount() == 2);
}

TEST(ActorFolders_RenameChecksNames) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid first = fixture.Create();
    const Guid second = fixture.Create();
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(tree.Read(*fixture.world, {}));
    CHECK(ActorFolders::CheckName(tree, first, "  ") == ActorFolderNameIssue::Empty);
    CHECK(ActorFolders::CheckName(tree, first, "a/b") == ActorFolderNameIssue::InvalidCharacter);
    CHECK(ActorFolders::CheckName(tree, first, "a\\b") == ActorFolderNameIssue::InvalidCharacter);
    CHECK(ActorFolders::CheckName(tree, first, "newfolder2") ==
          ActorFolderNameIssue::AlreadyExists);
    // 자기 이름의 대소문자만 바꾸는 것은 된다.
    CHECK(ActorFolders::CheckName(tree, first, "NEWFOLDER1") == ActorFolderNameIssue::None);
    String tooLong(fixture.allocator);
    for (usize count = 0; count <= Actor::MaxLabelBytes; ++count) {
        REQUIRE(tooLong.TryAppend("x"));
    }

    CHECK(ActorFolders::CheckName(tree, first, tooLong.View()) == ActorFolderNameIssue::TooLong);

    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    REQUIRE(fixture.Rename(first, "  Lights  "));
    CHECK(fixture.Is(first, "Lights", {}));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ActorFolders::RenameTitle);
    // 같은 이름은 기록하지 않는다.
    REQUIRE(fixture.Rename(first, "Lights"));
    CHECK(history.UndoCount() == before + 1);

    const CommandResult refused =
        ActorFolders::Rename(fixture.Target(), fixture.document->Revision(), second, "lights");
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::InvalidValue);
    CHECK(fixture.Is(second, "NewFolder2", {}));
    REQUIRE(history.Undo());
    CHECK(fixture.Is(first, "NewFolder1", {}));
}

TEST(ActorFolders_MoveChecksAndRenumbers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid outer = fixture.Create();
    const Guid other = fixture.Create();
    const Guid inner = fixture.Create(outer);
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(tree.Read(*fixture.world, {}));
    CHECK(ActorFolders::CheckMove(tree, outer, outer) == ActorFolderMoveIssue::IntoItself);
    CHECK(ActorFolders::CheckMove(tree, outer, inner) == ActorFolderMoveIssue::IntoItself);
    CHECK(ActorFolders::CheckMove(tree, inner, outer) == ActorFolderMoveIssue::AlreadyThere);
    CHECK(ActorFolders::CheckMove(tree, inner, {}) == ActorFolderMoveIssue::NameExists);
    CHECK(ActorFolders::CheckMove(tree, inner, other) == ActorFolderMoveIssue::None);
    CHECK(ActorFolders::CheckMove(tree, inner, Guid{1, 2}) == ActorFolderMoveIssue::UnknownFolder);

    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    const Guid moving[] = {outer};
    CHECK(fixture.MoveTo(inner, {}, moving).issue == CommandIssue::InvalidTarget);
    CHECK(fixture.MoveTo(other, {}, {}).issue == CommandIssue::NoTargets);
    CHECK(history.UndoCount() == before);

    // 맨 위에는 1과 2가 있으므로 3이 된다.
    const Guid up[] = {inner};
    REQUIRE(fixture.MoveTo({}, {}, up).IsSuccess());
    CHECK(fixture.Is(inner, "NewFolder3", {}));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ActorFolders::MoveTitle);
    // 이미 그 자리면 기록하지 않는다.
    REQUIRE(fixture.MoveTo({}, {}, up).IsSuccess());
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Is(inner, "NewFolder1", outer));
}

TEST(ActorFolders_MoveDetachesAndKeepsWorldTransform) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle parent = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle grandchild = fixture.Spawn<Actor>();
    const Vec3d offset(100.0, 20.0, 3.0);
    const auto locationOf = [&fixture](ObjectHandle actor) noexcept {
        auto location = fixture.world->With<SceneComponent>(
            fixture.RootOf(actor),
            [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d::Zero();
    };
    REQUIRE(fixture.Attach(child, parent) && fixture.Attach(grandchild, child));
    REQUIRE(fixture.world->With<SceneComponent>(
        fixture.RootOf(parent),
        [&offset](SceneComponent& value) noexcept { return value.SetRelativeLocation(offset); }));
    const Vec3d where = locationOf(child);
    CHECK(where == offset);

    const Guid folder = fixture.Create();
    const ObjectHandle moving[] = {child};
    const usize before = fixture.document->History().UndoCount();
    REQUIRE(fixture.MoveTo(folder, moving, {}).IsSuccess());
    CHECK(AttachParentActor(*fixture.world, child).IsNull());
    CHECK(AttachParentActor(*fixture.world, grandchild) == child);
    CHECK(locationOf(child) == where);
    CHECK(fixture.FolderOf(child) == folder && fixture.FolderOf(grandchild) == folder);
    CHECK(fixture.FolderOf(parent) == Guid{});
    CHECK(fixture.document->History().UndoCount() == before + 1);

    REQUIRE(fixture.document->History().Undo());
    CHECK(AttachParentActor(*fixture.world, child) == parent);
    CHECK(fixture.FolderOf(child) == Guid{} && fixture.FolderOf(grandchild) == Guid{});
}

TEST(ActorFolders_AttachFollowsTopmostParent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle top = fixture.Spawn<Actor>();
    const ObjectHandle middle = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle leaf = fixture.Spawn<Actor>();
    REQUIRE(fixture.Attach(middle, top) && fixture.Attach(leaf, child));
    const ObjectHandle one[] = {top};
    const Guid folder = fixture.Create({}, one);
    CHECK(fixture.FolderOf(middle) == folder && fixture.FolderOf(leaf) == Guid{});

    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    REQUIRE(fixture.Attach(child, middle));
    CHECK(fixture.FolderOf(child) == folder && fixture.FolderOf(leaf) == folder);
    CHECK(history.UndoCount() == before + 1);
    REQUIRE(history.Undo());
    CHECK(fixture.FolderOf(child) == Guid{} && fixture.FolderOf(leaf) == Guid{});
    REQUIRE(history.Redo());

    // 떼어도 옛 맨 위 부모의 폴더에 남는다.
    REQUIRE(fixture.structure.Detach({.document = fixture.document->Id()}, fixture.RootOf(child))
                .IsSuccess());
    CHECK(fixture.FolderOf(child) == folder && fixture.FolderOf(leaf) == folder);
}

TEST(ActorFolders_DeleteKeepsContents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid outer = fixture.Create();
    const Guid middle = fixture.Create(outer);
    const Guid inner = fixture.Create(middle);
    const Guid sibling = fixture.Create(outer);
    const ObjectHandle deep = fixture.Spawn<Actor>();
    const ObjectHandle near = fixture.Spawn<Actor>();
    const ObjectHandle inInner[] = {deep};
    const ObjectHandle inOuter[] = {near};
    REQUIRE(fixture.MoveTo(inner, inInner, {}).IsSuccess());
    REQUIRE(fixture.MoveTo(outer, inOuter, {}).IsSuccess());
    REQUIRE(fixture.Rename(inner, "Newfolder2"));

    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    CHECK(ActorFolders::Delete(fixture.Target(), fixture.document->Revision(), {}).issue ==
          CommandIssue::NoTargets);

    // 가운데를 지우면 안의 폴더가 위로 오고, 형제 이름과 겹쳐 번호가 오른다.
    const Guid one[] = {middle, middle};
    REQUIRE(ActorFolders::Delete(fixture.Target(), fixture.document->Revision(), one).IsSuccess());
    CHECK(fixture.FolderCount() == 3);
    CHECK(fixture.Is(inner, "Newfolder3", outer));
    CHECK(fixture.FolderOf(deep) == inner);
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ActorFolders::DeleteTitle);
    REQUIRE(history.Undo());
    CHECK(fixture.Is(inner, "Newfolder2", middle));

    // 부모와 자손을 함께 지우면 남는 가장 가까운 조상으로 간다.
    const Guid many[] = {inner, outer};
    REQUIRE(ActorFolders::Delete(fixture.Target(), fixture.document->Revision(), many).IsSuccess());
    CHECK(fixture.FolderCount() == 2);
    CHECK(fixture.FolderOf(deep) == middle && fixture.FolderOf(near) == Guid{});
    // 지우는 폴더(outer)의 이름은 비므로 그대로 쓴다.
    CHECK(fixture.Is(middle, "NewFolder1", {}));
    CHECK(fixture.Is(sibling, "NewFolder2", {}));
    REQUIRE(history.Undo());
    CHECK(fixture.FolderCount() == 4);
    CHECK(fixture.FolderOf(deep) == inner && fixture.FolderOf(near) == outer);
}

TEST(ActorFolders_CommonFolderOfSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn<Actor>();
    const ObjectHandle second = fixture.Spawn<Actor>();
    const ObjectHandle outside = fixture.Spawn<Actor>();
    const ObjectHandle both[] = {first, second};
    const Guid folder = fixture.Create({}, both);
    const Guid inner = fixture.Create(folder);
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(tree.Read(*fixture.world, {}));
    const Guid folders[] = {inner};
    const ObjectHandle mixed[] = {first, outside};
    CHECK(ActorFolders::CommonFolder(*fixture.world, tree, {}, {}) == Guid{});
    CHECK(ActorFolders::CommonFolder(*fixture.world, tree, both, folders) == folder);
    CHECK(ActorFolders::CommonFolder(*fixture.world, tree, mixed, {}) == Guid{});
}

// 부모 고리·없는 부모·없는 폴더는 맨 위에 보이고, 저장된 값은 그대로다.
TEST(ActorFolderTree_RepairsBrokenData) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid first{1, 1};
    const Guid second{1, 2};
    const Guid hanging{1, 3};
    const Guid orphan{1, 4};
    const Guid missing{9, 9};
    REQUIRE(fixture.Store(first, "First", second) && fixture.Store(second, "Second", first) &&
            fixture.Store(hanging, "Hanging", second) && fixture.Store(orphan, "Orphan", missing));
    ActorFolderTree tree(fixture.allocator);
    REQUIRE(tree.Read(*fixture.world, {}));
    CHECK(tree.Folders().Size() == 4);
    CHECK(tree.IssueCount() == 2);
    // first부터 따라가 second에서 first를 다시 만난다.
    CHECK(tree.Find(second)->parent == Guid{} && tree.Find(first)->parent == second);
    CHECK(tree.FirstIssue() == "Second");
    CHECK(tree.Find(hanging)->parent == second);
    CHECK(tree.Find(orphan)->parent == Guid{});
    CHECK(tree.IsInside(first, second) && !tree.IsInside(second, first));
    CHECK(tree.IsInside(orphan, {}));

    auto stored =
        fixture.world->With<Level>(fixture.world->PersistentLevel(), [&](Level& level) noexcept {
            return level.FindFolder(second)->parent == first;
        });
    CHECK(stored && stored.Value());
    CHECK(ActorFolders::WarnBrokenFolders(fixture.allocator, *fixture.world, {}));
}

// 폴더 복제(61.6절): 거부는 기록이 없고, 새 이름은 형제와도 사본끼리도 겹치지 않는다.
TEST(ActorFolders_DuplicateEmptyFolders) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid first = fixture.Create();
    const Guid second = fixture.Create();
    auto& history = fixture.document->History();
    const usize before = history.UndoCount();
    const uint64 revision = fixture.document->Revision();

    // 거부는 기록이 없고 created를 비운다.
    Array<Guid> created(fixture.allocator);
    REQUIRE(created.TryPushBack(first).IsOk());
    CHECK(fixture.Duplicate({}, {}, created).issue == CommandIssue::NoTargets);
    CHECK(created.IsEmpty());
    const Guid missing[] = {first, Guid{8, 8}};
    REQUIRE(created.TryPushBack(first).IsOk());
    const CommandResult refused = fixture.Duplicate(missing, {}, created);
    CHECK(refused.status == CommandStatus::Rejected);
    CHECK(refused.issue == CommandIssue::InvalidTarget);
    CHECK(created.IsEmpty());
    CHECK(history.UndoCount() == before && fixture.document->Revision() == revision);

    // 이름은 형제와도, 같이 만든 사본끼리도 겹치지 않게 번호가 오른다. 같은 폴더 둘은 하나다.
    const Guid folders[] = {second, first, second};
    REQUIRE(fixture.Duplicate(folders, {}, created).IsSuccess());
    REQUIRE(created.Size() == 3);
    CHECK(created[0] == created[2] && created[0] != created[1]);
    CHECK(created[0] != first && created[0] != second);
    CHECK(fixture.FolderCount() == 4);
    CHECK(fixture.Is(created[0], "NewFolder3", {}));
    CHECK(fixture.Is(created[1], "NewFolder4", {}));
    CHECK(fixture.Is(first, "NewFolder1", {}) && fixture.Is(second, "NewFolder2", {}));
    CHECK(history.UndoCount() == before + 1);
    CHECK(history.NextUndoTitle() == ActorFolders::DuplicateTitle);

    REQUIRE(history.Undo());
    CHECK(fixture.FolderCount() == 2);
    REQUIRE(history.Redo());
    CHECK(fixture.Is(created[0], "NewFolder3", {}) && fixture.Is(created[1], "NewFolder4", {}));
}

// 이름이 길이 상한에 닿은 폴더는 앞부분을 줄여 번호를 붙인다.
TEST(ActorFolders_DuplicateCutsLongNames) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    String longest(fixture.allocator);
    for (usize count = 0; count < Actor::MaxLabelBytes; ++count) {
        REQUIRE(longest.TryAppend("a").IsOk());
    }

    const Guid folder = fixture.Create();
    REQUIRE(fixture.Rename(folder, longest.View()));
    Array<Guid> created(fixture.allocator);
    const Guid folders[] = {folder};
    String expected(fixture.allocator);
    REQUIRE(expected.TryAssign(longest.View().SliceBytes(0, Actor::MaxLabelBytes - 1)).IsOk());
    REQUIRE(expected.TryAppend("1").IsOk());
    REQUIRE(fixture.Duplicate(folders, {}, created).IsSuccess());
    REQUIRE(created.Size() == 1);
    CHECK(fixture.Is(created[0], expected.View(), {}));
    CHECK(fixture.Is(folder, longest.View(), {}));
}

// 고른 폴더끼리의 부모 관계를 지킨다. 이름은 부모마다 따로 번호를 올린다.
TEST(ActorFolders_DuplicateKeepsChosenTree) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const Guid outer = fixture.Create();
    const Guid middle = fixture.Create(outer);
    const Guid inner = fixture.Create(middle);
    REQUIRE(fixture.Rename(inner, "Props"));

    // 자식을 먼저 주어도 새 부모 아래에 같은 이름으로 둔다.
    Array<Guid> created(fixture.allocator);
    const Guid tree[] = {inner, outer, middle};
    REQUIRE(fixture.Duplicate(tree, {}, created).IsSuccess());
    REQUIRE(created.Size() == 3);
    CHECK(fixture.FolderCount() == 6);
    CHECK(fixture.Is(created[1], "NewFolder2", {}));
    CHECK(fixture.Is(created[2], "NewFolder1", created[1]));
    CHECK(fixture.Is(created[0], "Props", created[2]));
    REQUIRE(fixture.document->History().Undo());
    CHECK(fixture.FolderCount() == 3);

    // 부모가 다르면 이름이 서로 밀리지 않는다.
    const Guid side = fixture.Create();
    const Guid twin = fixture.Create(side);
    REQUIRE(fixture.Rename(twin, "Props"));
    const Guid twins[] = {inner, twin};
    REQUIRE(fixture.Duplicate(twins, {}, created).IsSuccess());
    REQUIRE(created.Size() == 2);
    CHECK(fixture.Is(created[0], "Props1", middle) && fixture.Is(created[1], "Props1", side));
    REQUIRE(fixture.document->History().Undo());
    const Guid extra[] = {side, twin};
    REQUIRE(
        ActorFolders::Delete(fixture.Target(), fixture.document->Revision(), extra).IsSuccess());

    // 가운데를 고르지 않으면 안쪽의 사본은 원래 부모에 남는다(고른 것만 복제한다).
    const Guid gap[] = {outer, inner};
    REQUIRE(fixture.Duplicate(gap, {}, created).IsSuccess());
    REQUIRE(created.Size() == 2);
    CHECK(fixture.FolderCount() == 5);
    CHECK(fixture.Is(created[0], "NewFolder2", {}));
    CHECK(fixture.Is(created[1], "Props1", middle));
    CHECK(fixture.Is(middle, "NewFolder1", outer) && fixture.Is(inner, "Props", middle));
}

// 고른 폴더에 든 사본만 새 폴더로 옮긴다. 붙은 사본은 부모를 따른다.
TEST(ActorFolders_DuplicateMovesCopies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle root = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle other = fixture.Spawn<Actor>();
    const ObjectHandle outside = fixture.Spawn<Actor>();
    REQUIRE(fixture.Attach(child, root));
    const ObjectHandle inFolder[] = {root};
    const ObjectHandle inOther[] = {other};
    const Guid folder = fixture.Create({}, inFolder);
    const Guid unselected = fixture.Create({}, inOther);
    REQUIRE(fixture.FolderOf(child) == folder && fixture.FolderOf(other) == unselected);

    auto& history = fixture.document->History();
    Array<ObjectHandle> copies(fixture.allocator);
    const ObjectHandle all[] = {root, child, other, outside};
    REQUIRE(fixture.Copy(all, copies));
    REQUIRE(copies.Size() == 4);
    CHECK(fixture.FolderOf(copies[0]) == folder && fixture.FolderOf(copies[2]) == unselected);
    REQUIRE(AttachParentActor(*fixture.world, copies[1]) == copies[0]);

    // 고른 폴더의 사본만 옮기고, 붙은 사본은 부모를 따른다. 소스는 그대로다.
    const usize before = history.UndoCount();
    Array<Guid> created(fixture.allocator);
    const Guid folders[] = {folder};
    REQUIRE(fixture.Duplicate(folders, copies.View(), created).IsSuccess());
    REQUIRE(created.Size() == 1);
    CHECK(history.UndoCount() == before + 1);
    CHECK(fixture.FolderOf(copies[0]) == created[0] && fixture.FolderOf(copies[1]) == created[0]);
    CHECK(AttachParentActor(*fixture.world, copies[1]) == copies[0]);
    CHECK(fixture.FolderOf(copies[2]) == unselected && fixture.FolderOf(copies[3]) == Guid{});
    CHECK(fixture.FolderOf(root) == folder && fixture.FolderOf(child) == folder);

    REQUIRE(history.Undo());
    CHECK(fixture.FolderOf(copies[0]) == folder && fixture.FolderOf(copies[1]) == folder);
    CHECK(fixture.FolderCount() == 2);

    // 자식만 복제한 사본은 소스의 부모에 붙어 있으므로 부모의 폴더에 남는다.
    const ObjectHandle childOnly[] = {child};
    REQUIRE(fixture.Copy(childOnly, copies));
    REQUIRE(copies.Size() == 1);
    REQUIRE(AttachParentActor(*fixture.world, copies[0]) == root);
    REQUIRE(fixture.Duplicate(folders, copies.View(), created).IsSuccess());
    CHECK(fixture.FolderOf(copies[0]) == folder);
}

TEST(ActorFolders_DuplicateSkipsOtherLevels) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto second = fixture.world->CreateLevel("Other");
    REQUIRE(second.IsOk());
    const Guid folder = fixture.Create();
    // 다른 레벨에 id가 같은 폴더와 그 안의 Actor가 있다(레벨을 복제한 경우).
    const ObjectHandle away = fixture.Spawn<Actor>(second.Value());
    REQUIRE(!away.IsNull());
    REQUIRE(fixture.world
                ->With<Level>(second.Value(),
                              [&](Level& level) noexcept {
                                  return level.AddFolder(folder, "NewFolder1", {});
                              })
                .IsOk());
    ActorFolderTarget target = fixture.Target();
    target.level = second.Value();
    const ObjectHandle actors[] = {away};
    REQUIRE(
        ActorFolders::MoveTo(target, fixture.document->Revision(), folder, actors, {}).IsSuccess());

    Array<ObjectHandle> copies(fixture.allocator);
    REQUIRE(fixture.Copy(actors, copies));
    REQUIRE(copies.Size() == 1);
    REQUIRE(fixture.FolderOf(copies[0]) == folder);
    Array<Guid> created(fixture.allocator);
    const Guid folders[] = {folder};
    REQUIRE(fixture.Duplicate(folders, copies.View(), created).IsSuccess());
    CHECK(fixture.FolderCount() == 2);
    CHECK(fixture.FolderOf(copies[0]) == folder);
}

// 현재 폴더(46.6절): 되돌릴 수 있지만 내용이 아니라 revision이 그대로이고, 구독자가 바뀔 때마다
// 한 번씩 듣는다. 지운 폴더는 현재 폴더가 아니고 지우기를 되돌리면 다시 현재 폴더다.
TEST(ActorFolders_CurrentFolder) {
    struct Listener final : editor::DocumentListener {
        void OnRevisionChanged(const editor::EditDocument&, uint64) noexcept override {
            ++revisions;
        }

        void OnCurrentFolderChanged(const editor::EditDocument&) noexcept override {
            ++changes;
        }

        uint32 revisions = 0;
        uint32 changes = 0;
    };

    Fixture fixture;
    REQUIRE(fixture.Start());
    auto& history = fixture.document->History();
    const Guid props = fixture.Create();
    const Guid lights = fixture.Create();
    REQUIRE(props != Guid{} && lights != Guid{});
    const auto current = [&]() noexcept {
        ActorFolderTree tree(fixture.allocator);
        CHECK(tree.Read(*fixture.world, {}).IsOk());
        return ActorFolders::Current(*fixture.document, tree);
    };
    const auto set = [&](const Guid& folder) noexcept {
        return ActorFolders::SetCurrent(fixture.Target(), fixture.document->Revision(), folder);
    };
    CHECK(current() == Guid{});

    Listener listener;
    REQUIRE(fixture.document->AddListener(listener).IsOk());
    const usize undos = history.UndoCount();
    const uint64 revision = fixture.document->Revision();
    REQUIRE(set(props).IsSuccess());
    CHECK(current() == props);
    CHECK(history.UndoCount() == undos + 1);
    CHECK(history.NextUndoTitle() == "Make Current Folder");
    CHECK(fixture.document->Revision() == revision);
    CHECK(listener.changes == 1u);
    CHECK(listener.revisions == 0u);

    // 같은 폴더면 기록이 없고, 없는 폴더는 거부한다.
    CHECK(set(props).IsSuccess());
    CHECK(history.UndoCount() == undos + 1);
    const CommandResult missing = set(Guid{8, 8});
    CHECK(missing.status == CommandStatus::Rejected);
    CHECK(missing.issue == CommandIssue::InvalidTarget);
    CHECK(current() == props);

    REQUIRE(set(lights).IsSuccess());
    REQUIRE(set({}).IsSuccess());
    CHECK(history.NextUndoTitle() == "Clear Current Folder");
    CHECK(current() == Guid{});
    REQUIRE(history.Undo());
    CHECK(current() == lights);
    REQUIRE(history.Undo());
    CHECK(current() == props);
    REQUIRE(history.Redo());
    CHECK(current() == lights);
    CHECK(listener.changes == 6u);

    // 지우면 없는 것이고, 되돌리면 돌아온다.
    const Guid gone[] = {lights};
    REQUIRE(ActorFolders::Delete(fixture.Target(), fixture.document->Revision(), gone).IsSuccess());
    CHECK(current() == Guid{});
    CHECK(fixture.document->CurrentFolder() == lights);
    REQUIRE(history.Undo());
    CHECK(current() == lights);
    fixture.document->RemoveListener(listener);
}

} // namespace actor_folder_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
