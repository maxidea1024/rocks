#include "PlacedPrefabTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/ComponentAttachCheck.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/Primitives/TriggerBox.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 레벨에 놓은 prefab 인스턴스의 편집 거부 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.16절): 값, 구조, 부착, 폴더. 거부한 명령마다 알림이 하나이고 World와 기록은 그대로다.
// 숨기기는 된다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_tests_file {

using editor::ActorAttachCheck;
using editor::ActorFolders;
using editor::ActorFolderTarget;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::ComponentAttachAction;
using editor::ComponentDuplicateRefusal;
using editor::DocumentListener;
using editor::EditCommands;
using editor::EditDocument;
using editor::EditDocuments;
using editor::IsPlacedPrefabObject;
using editor::WorldCommands;
using editor::WorldDocument;
using placed_prefab_test::PlacedPrefabMark;
using world_fixture::CommandShapeKindPlain;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;
constexpr StringView LocationPath = "relativeTransform.translation.x";
constexpr double MovedLocation = 250.0;

struct RefusalCounter final : DocumentListener {
    void OnRevisionChanged(const EditDocument&, uint64) noexcept override {
        ++revisions;
    }

    void OnEditRefused(const EditDocument&, CommandIssue issue) noexcept override {
        ++refused;
        last = issue;
    }

    uint32 revisions = 0;
    uint32 refused = 0;
    CommandIssue last = CommandIssue::None;
};

// 편집 World 하나와 그 문서·명령이다. placed는 인스턴스의 Actor, plain은 보통 Actor다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "PlacedPrefab";
        desc.context = {0x504C414345ull, 1u};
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
            document->RemoveListener(counter);
            documents.Unregister(*document);
        }

        document.Reset();
        mark.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize() || !document->Start() ||
            !documents.Register(*document)) {
            return false;
        }

        started = true;
        plain = Spawn();
        placed = Spawn();
        auto made = UniquePtr<PlacedPrefabMark>::TryMake(allocator, *world);
        if (!made) {
            return false;
        }

        mark = Move(made.Value());
        document->SetPlacedPrefabsLocked(true);
        return !plain.IsNull() && mark->Place(placed) && document->AddListener(counter).IsOk();
    }

    ObjectHandle Spawn() noexcept {
        auto spawned = world->SpawnActor<Actor>();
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

    double LocationOf(ObjectHandle actor) noexcept {
        auto location =
            world->With<SceneComponent>(RootOf(actor), [](SceneComponent& value) noexcept {
                return value.RelativeTransform().translation.x;
            });
        return location ? location.Value() : -1.0;
    }

    usize ComponentCount(ObjectHandle actor) noexcept {
        auto count = world->GetComponents(actor, {});
        return count ? count.Value() : 0;
    }

    Guid FolderOf(ObjectHandle actor) noexcept {
        auto folder =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        return folder ? folder.Value() : Guid{};
    }

    CommandHeader Header() const noexcept {
        return {.document = document->Id()};
    }

    ActorFolderTarget Folders() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    // result가 인스턴스라 거부됐고, 알림이 딱 하나이며, 문서와 기록이 그대로인지다.
    bool IsRefused(const CommandResult& result) noexcept {
        const bool once = counter.refused == seenRefusals + 1;
        seenRefusals = counter.refused;
        return once && counter.last == CommandIssue::PlacedPrefab &&
               result.status == CommandStatus::Rejected &&
               result.issue == CommandIssue::PlacedPrefab && counter.revisions == 0 &&
               document->History().UndoCount() == 0 && !document->History().IsOpen();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<PlacedPrefabMark> mark;
    UniquePtr<WorldDocument> document;
    RefusalCounter counter;
    ObjectHandle plain;
    ObjectHandle placed;
    uint32 seenRefusals = 0;
    bool registered = false;
    bool started = false;
};

ErrorCode PlacedErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

template <class T>
ErrorCode PlacedErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

TEST(PlacedPrefab_RecognizesActorAndItsObjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    CHECK(IsPlacedPrefabObject(world, fixture.placed));
    CHECK(IsPlacedPrefabObject(world, fixture.RootOf(fixture.placed)));
    CHECK(!IsPlacedPrefabObject(world, fixture.plain));
    CHECK(!IsPlacedPrefabObject(world, fixture.RootOf(fixture.plain)));
    CHECK(!IsPlacedPrefabObject(world, world.PersistentLevel()));
    CHECK(!IsPlacedPrefabObject(world, ObjectHandle{}));

    REQUIRE(fixture.mark->Release(fixture.placed));
    CHECK(!IsPlacedPrefabObject(world, fixture.placed));

    // 하위 객체는 World가 세지 않아 Outer로 찾는다. 컴포넌트 아래에 있어도 그 Actor의 것이다.
    auto part = editor::NewSubobjectRecorded<CommandShapeKindPlain>(
        fixture.document->History(), world, fixture.RootOf(fixture.placed), "Part");
    REQUIRE(part);
    CHECK(!IsPlacedPrefabObject(world, part.Value()));
    REQUIRE(fixture.mark->Place(fixture.placed));
    CHECK(IsPlacedPrefabObject(world, part.Value()));
    CHECK(fixture.document->TargetIssue(part.Value()) == CommandIssue::PlacedPrefab);
    auto refused = editor::NewSubobjectRecorded<CommandShapeKindPlain>(
        fixture.document->History(), world, fixture.placed, "Other");
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
}

TEST(PlacedPrefab_RefusesValueEdits) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle placedRoot = fixture.RootOf(fixture.placed);
    const ObjectHandle plainRoot = fixture.RootOf(fixture.plain);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(world.Objects(), world.Access(), placedRoot, LocationPath, path));
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Float64;
    value.float64 = MovedLocation;

    const ObjectHandle one[] = {placedRoot};
    CHECK(
        fixture.IsRefused(fixture.commands.SetProperty(fixture.Header(), one, path.View(), value)));
    CHECK(fixture.IsRefused(
        fixture.commands.BeginInteractive(fixture.Header(), one, path.View(), "Move")));
    CHECK(fixture.document->OpenDrags() == 0);

    // 하나라도 인스턴스의 것이면 전체를 거부하고 그 색인을 준다.
    const ObjectHandle mixed[] = {plainRoot, placedRoot};
    const CommandResult both =
        fixture.commands.SetProperty(fixture.Header(), mixed, path.View(), value);
    CHECK(both.targetIndex == 1);
    CHECK(fixture.IsRefused(both));
    CHECK(fixture.LocationOf(fixture.plain) == 0.0);

    // 명령을 지나지 않는 쓰기도 막는다. 도구가 고른 것이 아니므로 알리지 않는다.
    auto direct = EditField(world.Objects(), world.Access(), one, path.View(), value,
                            EditChangeKind::Committed, EditOrigin::Tool);
    CHECK(!direct && direct.Error() == ErrorCode::Unsupported);
    CHECK(fixture.LocationOf(fixture.placed) == 0.0);
    CHECK(fixture.counter.refused == fixture.seenRefusals);

    // 묻기만 하면 알리지 않는다.
    CHECK(fixture.document->TargetIssue(placedRoot) == CommandIssue::PlacedPrefab);
    CHECK(fixture.counter.refused == fixture.seenRefusals);

    // 잠그지 않은 문서는 고친다.
    fixture.document->SetPlacedPrefabsLocked(false);
    CHECK(fixture.commands.SetProperty(fixture.Header(), one, path.View(), value).IsSuccess());
    CHECK(fixture.LocationOf(fixture.placed) == MovedLocation);
}

// 자식 Actor는 컴포넌트가 다시 만들어 고친 값이 남지 않는다. 레벨에서는 값을 고치지 못하고, 부모
// 컴포넌트의 값은 고친다.
TEST(ChildActorValues_RefusedInLevel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    auto mount = world.AddComponent<ChildActorComponent>(fixture.plain);
    REQUIRE(mount);
    REQUIRE(world.With<ChildActorComponent>(mount.Value(), [](ChildActorComponent& value) noexcept {
        return value.SetChildActorClass(ClassRef<Actor>(ObjectTypeIdOf<TriggerBox>()));
    }));
    const ObjectHandle child = world.ChildActorOf(mount.Value());
    REQUIRE(!child.IsNull());
    const ObjectHandle childRoot = fixture.RootOf(child);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(world.Objects(), world.Access(), childRoot, LocationPath, path));
    FieldValue value(fixture.allocator);
    value.kind = ValueKind::Float64;
    value.float64 = MovedLocation;

    const double before = fixture.LocationOf(child);
    const ObjectHandle targets[] = {childRoot};
    const CommandResult refused =
        fixture.commands.SetProperty(fixture.Header(), targets, path.View(), value);
    CHECK(refused.status == CommandStatus::Rejected && refused.issue == CommandIssue::ChildActor);
    CHECK(fixture.counter.refused == 1 && fixture.counter.last == CommandIssue::ChildActor);
    auto direct = EditField(world.Objects(), world.Access(), targets, path.View(), value,
                            EditChangeKind::Committed, EditOrigin::Tool);
    CHECK(!direct && direct.Error() == ErrorCode::Unsupported);
    CHECK(fixture.LocationOf(child) == before);
    CHECK(fixture.document->History().UndoCount() == 0);

    // 컴포넌트는 레벨이 저장한다.
    const ObjectHandle own[] = {mount.Value()};
    CHECK(fixture.commands.SetProperty(fixture.Header(), own, path.View(), value).IsSuccess());
    CHECK(world.ChildActorOf(mount.Value()) == child);

    // 레벨 편집이 아닌 문서는 고친다.
    fixture.document->SetPlacedPrefabsLocked(false);
    CHECK(fixture.commands.SetProperty(fixture.Header(), targets, path.View(), value).IsSuccess());
    CHECK(fixture.LocationOf(child) == MovedLocation);
}

TEST(PlacedPrefab_RefusesStructure) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle placedRoot = fixture.RootOf(fixture.placed);
    const ObjectHandle plainRoot = fixture.RootOf(fixture.plain);
    const TypeId scene = GeneratedType<SceneComponent>::Id();

    const ObjectHandle doomed[] = {fixture.plain, fixture.placed};
    CHECK(fixture.IsRefused(fixture.structure.DestroyObjects(fixture.Header(), doomed)));
    CHECK(!world.IsPendingDestroy(fixture.plain) && !world.IsPendingDestroy(fixture.placed));

    CHECK(fixture.IsRefused(
        fixture.structure.AddComponent(fixture.Header(), fixture.placed, scene, false)));
    CHECK(fixture.ComponentCount(fixture.placed) == 1);

    // 자식이나 부모 어느 쪽이 인스턴스의 것이어도 붙이지 않는다.
    CHECK(fixture.IsRefused(fixture.structure.Attach(fixture.Header(), placedRoot, plainRoot)));
    CHECK(fixture.IsRefused(fixture.structure.Attach(fixture.Header(), plainRoot, placedRoot)));
    CHECK(fixture.IsRefused(fixture.structure.Detach(fixture.Header(), placedRoot)));

    const ObjectHandle sources[] = {placedRoot};
    Array<ObjectHandle> copies(fixture.allocator);
    CHECK(fixture.IsRefused(
        fixture.structure.DuplicateComponents(fixture.Header(), sources, false, copies)));
    CHECK(copies.IsEmpty());
}

TEST(PlacedPrefab_RecordedEditsFailBeforeChangingAnything) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    editor::TransactionHistory& history = fixture.document->History();
    const ObjectHandle placedRoot = fixture.RootOf(fixture.placed);
    const ObjectHandle plainRoot = fixture.RootOf(fixture.plain);
    const ObjectHandle doomed[] = {fixture.plain, fixture.placed};
    const TypeId scene = GeneratedType<SceneComponent>::Id();
    ObjectHandle copies[1];

    // 기록하지 않는 길과 기록하는 길이 같은 답이다. 기록하는 길은 전에 Fatal이었다.
    const auto check = [&]() noexcept {
        CHECK(PlacedErrorOf(editor::DestroyActorsRecorded(history, world, doomed)) ==
              ErrorCode::Unsupported);
        CHECK(PlacedErrorOf(editor::AddComponentRecorded(history, world, fixture.placed, scene)) ==
              ErrorCode::Unsupported);
        CHECK(PlacedErrorOf(editor::AttachRecorded(history, world, placedRoot, plainRoot)) ==
              ErrorCode::Unsupported);
        CHECK(PlacedErrorOf(editor::AttachRecorded(history, world, plainRoot, placedRoot)) ==
              ErrorCode::Unsupported);
        CHECK(PlacedErrorOf(editor::DetachRecorded(history, world, placedRoot)) ==
              ErrorCode::Unsupported);
        CHECK(PlacedErrorOf(editor::DuplicateComponentsRecorded(
                  history, world, Span<const ObjectHandle>(&placedRoot, 1), copies)) ==
              ErrorCode::Unsupported);
    };
    check();
    auto begun = history.Begin("Edit");
    REQUIRE(begun);
    check();
    REQUIRE(history.End(begun.Value()));
    CHECK(history.UndoCount() == 0);
    CHECK(!world.IsPendingDestroy(fixture.plain) && !world.IsPendingDestroy(fixture.placed));
    CHECK(fixture.ComponentCount(fixture.placed) == 1);
}

TEST(PlacedPrefab_ChecksTellTheReason) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    CHECK(editor::CheckAttachActor(world, fixture.placed, fixture.plain) ==
          ActorAttachCheck::PlacedPrefab);
    CHECK(editor::CheckAttachActor(world, fixture.plain, fixture.placed) ==
          ActorAttachCheck::PlacedPrefab);
    CHECK(editor::CheckAttachActor(world, fixture.placed, fixture.placed) ==
          ActorAttachCheck::Self);
    CHECK(editor::CheckDetachActor(world, fixture.placed) == ActorAttachCheck::PlacedPrefab);

    const ObjectHandle root = fixture.RootOf(fixture.placed);
    auto duplicate = editor::CheckComponentDuplicate(world, root);
    REQUIRE(duplicate);
    CHECK(duplicate.Value() == ComponentDuplicateRefusal::PrefabInstance);
    const ObjectHandle dragged[] = {root};
    CHECK(editor::CheckAttachComponents(world, dragged, fixture.placed).action ==
          ComponentAttachAction::PlacedPrefab);
}

TEST(PlacedPrefab_HidingStillWorks) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle actors[] = {fixture.placed};
    CHECK(fixture.structure.SetActorsHidden(fixture.Header(), actors, true).IsSuccess());
    CHECK(fixture.world->IsActorTemporarilyHiddenInEditor(fixture.placed));
    CHECK(fixture.counter.refused == 0);
}

TEST(PlacedPrefab_FoldersRefuseMovingAndSkipOnDelete) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle both[] = {fixture.plain, fixture.placed};
    Guid created;
    CHECK(fixture.IsRefused(ActorFolders::Create(fixture.Folders(), fixture.document->Revision(),
                                                 Guid{}, both, {}, created)));

    const ObjectHandle one[] = {fixture.plain};
    REQUIRE(ActorFolders::Create(fixture.Folders(), fixture.document->Revision(), Guid{}, one, {},
                                 created)
                .IsSuccess());
    CHECK(fixture.FolderOf(fixture.plain) == created);

    // 인스턴스의 Actor가 그 폴더에 있어도(원형이 정한 값) 폴더를 지울 수 있다.
    fixture.document->SetPlacedPrefabsLocked(false);
    const ObjectHandle placed[] = {fixture.placed};
    REQUIRE(fixture.mark->Release(fixture.placed));
    REQUIRE(
        ActorFolders::MoveTo(fixture.Folders(), fixture.document->Revision(), created, placed, {})
            .IsSuccess());
    REQUIRE(fixture.mark->Place(fixture.placed));
    fixture.document->SetPlacedPrefabsLocked(true);

    const uint32 refused = fixture.counter.refused;
    const Guid folders[] = {created};
    CHECK(
        ActorFolders::Delete(fixture.Folders(), fixture.document->Revision(), folders).IsSuccess());
    CHECK(fixture.counter.refused == refused);
    CHECK(fixture.FolderOf(fixture.plain) == Guid{});
    CHECK(fixture.FolderOf(fixture.placed) == created);
}

} // namespace placed_prefab_tests_file

#endif
