#include "../Private/Tryout/TryoutWorldSource.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 도는 게임의 World를 보이는 소스와 볼 World를 고르는 view의
// 시험이다(Docs/Design/RocksStrata 54.8절 ST10d1b): World를 열고 따라가고 놓는 때의 알림, 죽은
// Actor가 선택에서 빠짐, 값 명령이 지나는 문, 구조 명령 거부, Tryout이 시작되고 끝날 때의 전환과
// 고정, 편집 선택이 남음.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace tryout_world_source_tests_file {

using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocumentGate;
using editor::EditorWorldChoice;
using editor::EditorWorldSource;
using editor::EditorWorldSourceListener;
using editor::EditorWorldView;
using editor::SelectionEdit;
using editor::SelectionMode;
using editor::TryoutWorldSource;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 소스 시험 World 하나다. serial마다 문맥이 다르다.
struct SourceWorld {
    SourceWorld(Allocator& allocator, TypeRegistry& types, uint32 serial, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = "SourceWorld";
        desc.context = {0x535243574Cull, serial};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    bool Start() noexcept {
        return world && world->Initialize().IsOk() &&
               (world->Kind() == WorldKind::Editor || world->BeginPlay().IsOk());
    }

    ObjectHandle Spawn(Guid entity = {}) noexcept {
        SpawnParams params;
        params.entityGuid = entity;
        auto spawned = world->SpawnActor<Actor>(params);
        if (!spawned) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(spawned.Value());
        const bool set = root && world->With<Actor>(spawned.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        });
        return set ? spawned.Value() : ObjectHandle{};
    }

    UniquePtr<World> world;
};

// 명령이 드나드는 것을 세는 문이다.
class SourceGate final : public EditDocumentGate {
public:
    Result<void> Enter() noexcept override {
        if (closed) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        ++entered;
        ++depth;
        return Result<void>::Success();
    }

    void Leave() noexcept override {
        --depth;
    }

    bool closed = false;
    int entered = 0;
    int depth = 0;
};

// 받은 알림을 센다.
class SourceEars final : public EditorWorldSourceListener {
public:
    void OnWorldReleasing(EditorWorldSource& source) noexcept override {
        ++releasing;
        // 놓는 동안에는 앞 World와 문서가 살아 있다.
        sawWorld = source.GetWorld() != nullptr && source.Document() != nullptr;
    }

    void OnWorldChanged(EditorWorldSource&) noexcept override {
        ++changed;
    }

    void OnWorldAdvanced(EditorWorldSource&, bool structureChanged) noexcept override {
        ++advanced;
        structure += structureChanged ? 1 : 0;
    }

    void OnFrameRequested(EditorWorldSource&, Span<const ObjectHandle> objects) noexcept override {
        framed += static_cast<int>(objects.Size());
    }

    void OnInspectRequested(EditorWorldSource&,
                            Span<const ObjectHandle> objects) noexcept override {
        inspected += static_cast<int>(objects.Size());
    }

    void Reset() noexcept {
        releasing = changed = advanced = structure = framed = inspected = 0;
        sawWorld = false;
    }

    int releasing = 0;
    int changed = 0;
    int advanced = 0;
    int structure = 0;
    int framed = 0;
    int inspected = 0;
    bool sawWorld = false;
};

struct SourceFixture {
    SourceFixture() noexcept
        : types(allocator), modules(types, allocator), game(allocator, types, 1, WorldKind::Tryout),
          source(allocator, gate) {
        ready =
            RegisterWorldTypes(modules).IsOk() && game.Start() && source.AddListener(ears).IsOk();
    }

    ~SourceFixture() {
        source.RemoveListener(ears);
        source.Follow(nullptr);
        game.world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    SourceWorld game;
    SourceGate gate;
    SourceEars ears;
    TryoutWorldSource source;
    bool ready = false;
};

CommandHeader HeaderOf(const EditorWorldSource& source) noexcept {
    CommandHeader header;
    header.document = source.Document()->Id();
    header.expectedRevision = source.Document()->Revision();
    return header;
}

CommandResult SelectActor(EditorWorldSource& source, ObjectHandle actor) noexcept {
    const ObjectHandle handles[] = {actor};
    return source.Commands().Select(
        HeaderOf(source), SelectionEdit{.mode = SelectionMode::Replace, .handles = handles});
}

CommandResult SetActorLabel(Allocator& allocator, EditorWorldSource& source, ObjectHandle actor,
                            StringView label) noexcept {
    World& world = *source.GetWorld();
    PropertyPathBuffer path;
    FieldValue value(allocator);
    value.kind = ValueKind::Utf8String;
    CHECK(ParsePropertyPath(world.Objects(), world.Access(), actor, Actor::LabelFieldName, path));
    CHECK(value.string.TryAssign(label));
    const ObjectHandle targets[] = {actor};
    return source.Commands().SetProperty(HeaderOf(source), targets, path.View(), value);
}

bool HasLabel(World& world, ObjectHandle actor, StringView label) noexcept {
    auto same =
        world.With<Actor>(actor, [label](Actor& value) noexcept { return value.Label() == label; });
    return same && same.Value();
}

} // namespace

TEST(TryoutWorldSource_FollowsTheGameWorld) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    TryoutWorldSource& source = fixture.source;
    source.Follow(nullptr);
    CHECK(!source.IsOpen() && fixture.ears.changed == 0);

    World& world = *fixture.game.world;
    source.Follow(&world);
    REQUIRE(source.IsOpen());
    CHECK(source.GetWorld() == &world && source.Document() != nullptr);
    CHECK(source.Level() == world.PersistentLevel());
    CHECK(source.Types() == &fixture.types);
    CHECK(fixture.ears.releasing == 0 && fixture.ears.changed == 1);
    const uint64 generation = source.Generation();

    // 같은 World면 한 프레임이 지난 것이다.
    source.Follow(&world);
    CHECK(fixture.ears.changed == 1 && fixture.ears.advanced == 1 && fixture.ears.structure == 0);

    // 게임이 끝나면 앞 World가 살아 있을 때 놓는다고 알리고, 바뀌었다는 것은 다음 따라가기가
    // 알린다.
    source.Release(world);
    CHECK(!source.IsOpen() && source.GetWorld() == nullptr);
    CHECK(fixture.ears.releasing == 1 && fixture.ears.sawWorld && fixture.ears.changed == 1);
    source.Follow(&world);
    CHECK(!source.IsOpen());
    CHECK(fixture.ears.changed == 2 && source.Generation() != generation);
    source.Follow(&world);
    CHECK(fixture.ears.changed == 2);
}

TEST(TryoutWorldSource_MovesToTheNextMap) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld next(fixture.allocator, fixture.types, 2, WorldKind::Tryout);
    REQUIRE(next.Start());
    TryoutWorldSource& source = fixture.source;
    source.Follow(fixture.game.world.Get());
    REQUIRE(source.IsOpen());
    fixture.ears.Reset();

    // 놓지 않고 바로 다른 World가 와도 앞 문서를 먼저 놓는다.
    source.Follow(next.world.Get());
    CHECK(fixture.ears.releasing == 1 && fixture.ears.changed == 1);
    CHECK(source.GetWorld() == next.world.Get());

    // 보지 않는 World가 끝나는 것은 상관없다.
    source.Release(*fixture.game.world);
    CHECK(source.IsOpen() && fixture.ears.releasing == 1);
    source.Follow(nullptr);
    CHECK(!source.IsOpen() && fixture.ears.changed == 2);
}

TEST(TryoutWorldSource_FollowsActorsAndSelection) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.game.world;
    const ObjectHandle kept = fixture.game.Spawn();
    const ObjectHandle dying = fixture.game.Spawn();
    REQUIRE(!kept.IsNull() && !dying.IsNull());
    REQUIRE(world.Tick(FrameSeconds));
    TryoutWorldSource& source = fixture.source;
    source.Follow(&world);
    REQUIRE(source.IsOpen());
    CHECK(SelectActor(source, dying).IsSuccess());
    CHECK(source.Document()->Selection().Count() == 1);

    // 게임이 지운 Actor는 다음 따라가기에서 선택에서 빠지고 구조가 바뀌었다고 알린다.
    REQUIRE(world.DestroyActor(dying));
    REQUIRE(world.Tick(FrameSeconds));
    fixture.ears.Reset();
    source.Follow(&world);
    CHECK(source.Document()->Selection().Count() == 0);
    CHECK(fixture.ears.advanced == 1 && fixture.ears.structure == 1);
    source.Follow(&world);
    CHECK(fixture.ears.advanced == 2 && fixture.ears.structure == 1);

    // 새 Actor와 붙이기도 알린다.
    const ObjectHandle made = fixture.game.Spawn();
    REQUIRE(!made.IsNull());
    REQUIRE(world.Tick(FrameSeconds));
    source.Follow(&world);
    CHECK(fixture.ears.structure == 2);
    const auto rootOf = [&world](ObjectHandle actor) noexcept {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };
    const ObjectHandle parent = rootOf(kept);
    REQUIRE(world.With<SceneComponent>(
        rootOf(made), [parent](SceneComponent& value) noexcept { return value.AttachTo(parent); }));
    source.Follow(&world);
    CHECK(fixture.ears.structure == 3);
}

TEST(TryoutWorldSource_EditsOnlyValuesThroughTheGate) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    World& world = *fixture.game.world;
    const ObjectHandle actor = fixture.game.Spawn();
    REQUIRE(!actor.IsNull());
    TryoutWorldSource& source = fixture.source;
    source.Follow(&world);
    REQUIRE(source.IsOpen());

    CHECK(SetActorLabel(fixture.allocator, source, actor, "Renamed").IsSuccess());
    CHECK(HasLabel(world, actor, "Renamed"));
    CHECK(fixture.gate.entered > 0 && fixture.gate.depth == 0);
    CHECK(source.Commands().Undo(HeaderOf(source)).IsSuccess());
    CHECK(!HasLabel(world, actor, "Renamed"));
    CHECK(fixture.gate.depth == 0);

    // 게임이 바쁘면 값도 고칠 수 없다.
    fixture.gate.closed = true;
    const CommandResult busy = SetActorLabel(fixture.allocator, source, actor, "Busy");
    CHECK(busy.status == CommandStatus::Rejected && busy.error == ErrorCode::Busy);
    CHECK(!HasLabel(world, actor, "Busy"));
    fixture.gate.closed = false;

    // Actor를 지우는 명령은 문이 있는 문서를 받지 않는다.
    const ObjectHandle targets[] = {actor};
    const CommandResult refused =
        source.StructureCommands().DestroyObjects(HeaderOf(source), targets);
    CHECK(refused.status == CommandStatus::Rejected);
    CHECK(refused.issue == CommandIssue::UnsupportedDocument);
    CHECK(!world.IsPendingDestroy(actor));
    CHECK(fixture.gate.depth == 0);

    // 문이 닫혀 있어도 끝나는 World의 문서는 놓는다.
    fixture.gate.closed = true;
    source.Release(world);
    CHECK(!source.IsOpen());
    fixture.gate.closed = false;
}

// 게임 World에는 없는 편집 이름과 폴더를 편집 World의 짝에서 옮긴다. 게임이 정한 이름은 두고,
// 도중에 생긴 Actor도 옮긴다. 짝이 없는 다른 맵에는 폴더도 넣지 않는다.
TEST(TryoutWorldSource_BringsEditorNamesAndFolders) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    REQUIRE(edit.Start());
    SourceGate editGate;
    TryoutWorldSource edited(fixture.allocator, editGate);
    edited.Follow(edit.world.Get());
    REQUIRE(edited.IsOpen());
    constexpr Guid Door{0x4e414d45ull, 1};
    constexpr Guid Lamp{0x4e414d45ull, 2};
    constexpr Guid Late{0x4e414d45ull, 3};
    constexpr Guid Props{0x4e414d45ull, 10};
    constexpr Guid Empty{0x4e414d45ull, 11};
    REQUIRE(edit.world->With<Level>(edited.Level(), [&](Level& level) noexcept {
        if (auto added = level.AddFolder(Props, "Props", Guid{}); !added) {
            return added;
        }

        return level.AddFolder(Empty, "Empty", Props);
    }));
    const auto place = [](SourceWorld& scene, Guid entity, StringView label, Guid folder) noexcept {
        const ObjectHandle actor = scene.Spawn(entity);
        CHECK(scene.world->With<Actor>(actor, [&](Actor& value) noexcept {
            value.SetFolderId(folder);
            return value.SetLabel(label);
        }));
        return actor;
    };
    (void)place(edit, Door, "Main Door", Props);
    (void)place(edit, Lamp, "Lamp", Guid{});
    (void)place(edit, Late, "Late", Props);

    World& game = *fixture.game.world;
    const ObjectHandle door = fixture.game.Spawn(Door);
    const ObjectHandle lamp = place(fixture.game, Lamp, "Lit Lamp", Guid{});
    const ObjectHandle own = fixture.game.Spawn();
    REQUIRE(!door.IsNull() && !lamp.IsNull() && !own.IsNull());
    TryoutWorldSource source(fixture.allocator, fixture.gate, &edited);
    SourceEars ears;
    REQUIRE(source.AddListener(ears));
    source.Follow(&game);
    REQUIRE(source.IsOpen());
    CHECK(HasLabel(game, door, "Main Door"));
    CHECK(HasLabel(game, lamp, "Lit Lamp"));
    CHECK(HasLabel(game, own, ""));
    const auto folderOf = [&game](ObjectHandle actor) noexcept {
        auto folder =
            game.With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        return folder ? folder.Value() : Guid{};
    };
    CHECK(folderOf(door) == Props && folderOf(lamp) == Guid{});
    REQUIRE(game.With<Level>(source.Level(), [&](Level& level) noexcept {
        CHECK(level.Folders().Size() == 2);
        const LevelFolder* empty = level.FindFolder(Empty);
        CHECK(empty != nullptr && empty->label.View() == "Empty" && empty->parent == Props);
        return Result<void>::Success();
    }));

    // 도중에 생긴 Actor다. 이름을 옮긴 것만으로는 구조가 또 바뀌었다고 하지 않는다.
    const ObjectHandle late = fixture.game.Spawn(Late);
    REQUIRE(!late.IsNull());
    REQUIRE(game.Tick(FrameSeconds));
    source.Follow(&game);
    CHECK(HasLabel(game, late, "Late") && folderOf(late) == Props);
    CHECK(ears.structure == 1);
    source.Follow(&game);
    CHECK(ears.structure == 1);
    // 게임이 이름을 바꾸면 알린다.
    REQUIRE(game.With<Actor>(own, [](Actor& value) noexcept { return value.SetLabel("Spawned"); }));
    source.Follow(&game);
    CHECK(ears.structure == 2);

    // 편집하던 레벨과 상관없는 맵이다.
    SourceWorld next(fixture.allocator, fixture.types, 3, WorldKind::Tryout);
    REQUIRE(next.Start());
    REQUIRE(!next.Spawn(Guid{0x4e414d45ull, 99}).IsNull());
    source.Follow(next.world.Get());
    REQUIRE(source.IsOpen());
    REQUIRE(next.world->With<Level>(source.Level(), [](Level& level) noexcept {
        CHECK(level.Folders().Size() == 0);
        return Result<void>::Success();
    }));
    source.RemoveListener(ears);
    source.Follow(nullptr);
    edited.Follow(nullptr);
}

TEST(EditorWorldView_ShowsTheGameWhileItRuns) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    // 편집 쪽은 같은 소스 형식을 편집 World로 쓴다(view는 둘의 형식을 모른다).
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    REQUIRE(edit.Start());
    const ObjectHandle chosen = edit.Spawn();
    REQUIRE(!chosen.IsNull());
    SourceGate editGate;
    TryoutWorldSource levels(fixture.allocator, editGate);
    levels.Follow(edit.world.Get());
    REQUIRE(levels.IsOpen());
    CHECK(SelectActor(levels, chosen).IsSuccess());

    EditorWorldView view(fixture.allocator, levels, fixture.source);
    SourceEars ears;
    REQUIRE(view.Initialize());
    CHECK(view.Initialize().Error() == ErrorCode::AlreadyExists);
    REQUIRE(view.AddListener(ears));
    CHECK(!view.ShowsTryout() && view.GetWorld() == edit.world.Get());

    // 돌지 않는 게임은 고를 수 없다.
    view.Choose(EditorWorldChoice::Tryout);
    CHECK(view.Choice() == EditorWorldChoice::Auto && ears.changed == 0);

    // 게임이 시작되면 저절로 바뀐다. 앞 World는 살아 있다.
    const uint64 generation = view.Generation();
    fixture.source.Follow(fixture.game.world.Get());
    CHECK(view.ShowsTryout() && view.GetWorld() == fixture.game.world.Get());
    CHECK(ears.releasing == 1 && ears.changed == 1 && ears.sawWorld);
    CHECK(view.Generation() != generation);

    // 보이는 쪽의 알림만 온다.
    ears.Reset();
    fixture.source.Follow(fixture.game.world.Get());
    levels.Follow(edit.world.Get());
    CHECK(ears.advanced == 1);
    const ObjectHandle objects[] = {chosen};
    levels.RequestFrame(objects);
    CHECK(ears.framed == 0);
    view.RequestFrame(objects);
    CHECK(ears.framed == 1);
    // 편집 모드가 보여 달라는 편집 World의 객체는 게임을 보는 동안 오지 않는다.
    levels.RequestInspect(objects);
    CHECK(ears.inspected == 0);
    view.RequestInspect(objects);
    CHECK(ears.inspected == 1);

    // 편집 World로 고정했다가 되돌린다. 편집 선택은 그대로다.
    ears.Reset();
    view.Choose(EditorWorldChoice::Editor);
    CHECK(!view.ShowsTryout() && ears.releasing == 1 && ears.changed == 1);
    CHECK(view.Document()->Selection().Contains(chosen));
    levels.RequestInspect(objects);
    CHECK(ears.inspected == 1);
    view.Choose(EditorWorldChoice::Editor);
    CHECK(ears.changed == 1);
    view.Choose(EditorWorldChoice::Tryout);
    CHECK(view.ShowsTryout() && ears.changed == 2);

    // 끝나면 편집 World로 돌아가고 고정이 풀린다.
    ears.Reset();
    fixture.source.Release(*fixture.game.world);
    CHECK(ears.releasing == 1 && ears.changed == 0);
    fixture.source.Follow(nullptr);
    CHECK(ears.releasing == 1 && ears.changed == 1);
    CHECK(!view.ShowsTryout() && view.Choice() == EditorWorldChoice::Auto);
    CHECK(view.Document()->Selection().Contains(chosen));
    view.RemoveListener(ears);
}

TEST(EditorWorldView_KeepsTheEditorWorldPinned) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    REQUIRE(edit.Start());
    SourceGate editGate;
    TryoutWorldSource levels(fixture.allocator, editGate);
    levels.Follow(edit.world.Get());
    EditorWorldView view(fixture.allocator, levels, fixture.source);
    SourceEars ears;
    REQUIRE(view.Initialize());
    REQUIRE(view.AddListener(ears));

    // 편집 World에 고정하면 게임이 시작되고 끝나도 그대로다.
    view.Choose(EditorWorldChoice::Editor);
    fixture.source.Follow(fixture.game.world.Get());
    CHECK(!view.ShowsTryout() && ears.changed == 0);
    fixture.source.Follow(nullptr);
    CHECK(view.Choice() == EditorWorldChoice::Editor && ears.changed == 0);

    // 편집 레벨을 바꾸면 그대로 전한다.
    levels.Follow(nullptr);
    CHECK(ears.releasing == 1 && ears.changed == 1 && !view.IsOpen());
    view.RemoveListener(ears);
}

TEST(EditorWorldView_WaitsForTheNextGameWorld) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    // 놓은 World는 다시 열지 않으므로 다음 맵은 새 World다.
    SourceWorld next(fixture.allocator, fixture.types, 3, WorldKind::Tryout);
    REQUIRE(edit.Start() && next.Start());
    SourceGate editGate;
    TryoutWorldSource levels(fixture.allocator, editGate);
    levels.Follow(edit.world.Get());
    EditorWorldView view(fixture.allocator, levels, fixture.source);
    SourceEars ears;
    REQUIRE(view.Initialize());
    REQUIRE(view.AddListener(ears));
    fixture.source.Follow(fixture.game.world.Get());
    view.Choose(EditorWorldChoice::TryoutOnly);
    CHECK(view.ShowsTryout() && view.IsOpen());

    // 게임 World가 없는 동안 편집 World로 넘어가지 않는다.
    ears.Reset();
    fixture.source.Follow(nullptr);
    CHECK(ears.releasing == 1 && ears.changed == 1);
    CHECK(view.ShowsTryout() && !view.IsOpen() && view.GetWorld() == nullptr);
    CHECK(view.Choice() == EditorWorldChoice::TryoutOnly);
    fixture.source.Follow(next.world.Get());
    CHECK(ears.changed == 2 && view.GetWorld() == next.world.Get());

    // World가 없을 때도 편집 World로 돌아갈 수 있다.
    fixture.source.Follow(nullptr);
    view.Choose(EditorWorldChoice::Editor);
    CHECK(!view.ShowsTryout() && view.GetWorld() == edit.world.Get());
    view.RemoveListener(ears);
}

// 플레이어가 여럿이면 Auto는 주 플레이어고, 고른 플레이어의 World가 없어지면 Auto로 돌아간다.
// 명령은 보이는 게임에만 닿는다(Docs/Design/RocksStrata 57.4절 10).
TEST(EditorWorldView_ChoosesAmongPlayers) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    SourceWorld other(fixture.allocator, fixture.types, 3, WorldKind::Tryout);
    REQUIRE(edit.Start() && other.Start());
    SourceGate editGate;
    SourceGate otherGate;
    TryoutWorldSource levels(fixture.allocator, editGate);
    TryoutWorldSource second(fixture.allocator, otherGate);
    levels.Follow(edit.world.Get());
    const Guid entity{0x55, 0x56};
    const ObjectHandle mine = fixture.game.Spawn(entity);
    const ObjectHandle theirs = other.Spawn(entity);
    REQUIRE(!mine.IsNull() && !theirs.IsNull());

    EditorWorldView view(fixture.allocator, levels, fixture.source);
    SourceEars ears;
    REQUIRE(view.Initialize());
    REQUIRE(view.AddListener(ears));
    REQUIRE(view.AddTryout(second));
    CHECK(view.AddTryout(second).Error() == ErrorCode::AlreadyExists);
    CHECK(view.AddTryout(fixture.source).Error() == ErrorCode::AlreadyExists);
    CHECK(view.TryoutCount() == 2);

    // 둘째 게임만 돌면 저절로 보이지 않는다.
    second.Follow(other.world.Get());
    CHECK(!view.ShowsTryout() && ears.changed == 0);
    fixture.source.Follow(fixture.game.world.Get());
    CHECK(view.ShowsTryout() && view.ShownPlayer() == 0);

    ears.Reset();
    view.Choose(EditorWorldChoice::Tryout, 2);
    CHECK(view.Choice() == EditorWorldChoice::Auto && ears.changed == 0);
    view.Choose(EditorWorldChoice::Tryout, 1);
    CHECK(view.GetWorld() == other.world.Get() && view.ShownPlayer() == 1);
    CHECK(view.ChosenPlayer() == 1 && ears.releasing == 1 && ears.changed == 1);

    CHECK(SetActorLabel(fixture.allocator, view, theirs, "Second").IsSuccess());
    CHECK(HasLabel(*other.world, theirs, "Second"));
    CHECK(!HasLabel(*fixture.game.world, mine, "Second"));
    CHECK(otherGate.entered > 0 && fixture.gate.entered == 0);

    // 주 플레이어의 알림은 오지 않는다. 고른 게임이 끝나면 주 플레이어로 돌아간다.
    ears.Reset();
    fixture.source.Follow(fixture.game.world.Get());
    CHECK(ears.advanced == 0);
    second.Follow(nullptr);
    CHECK(view.Choice() == EditorWorldChoice::Auto && view.ShownPlayer() == 0);
    CHECK(view.GetWorld() == fixture.game.world.Get() && ears.changed == 1);
    view.RemoveListener(ears);
}

// 고른 게임이 맵을 옮기는 사이에 다른 게임이 알려도 고른 것을 지킨다.
TEST(EditorWorldView_KeepsThePlayerThatChangesMaps) {
    SourceFixture fixture;
    REQUIRE(fixture.ready);
    SourceWorld edit(fixture.allocator, fixture.types, 2, WorldKind::Editor);
    SourceWorld other(fixture.allocator, fixture.types, 3, WorldKind::Tryout);
    SourceWorld nextMap(fixture.allocator, fixture.types, 4, WorldKind::Tryout);
    SourceWorld otherNextMap(fixture.allocator, fixture.types, 5, WorldKind::Tryout);
    REQUIRE(edit.Start() && other.Start() && nextMap.Start() && otherNextMap.Start());
    SourceGate editGate;
    SourceGate otherGate;
    TryoutWorldSource levels(fixture.allocator, editGate);
    TryoutWorldSource second(fixture.allocator, otherGate);
    levels.Follow(edit.world.Get());
    EditorWorldView view(fixture.allocator, levels, fixture.source);
    REQUIRE(view.Initialize());
    REQUIRE(view.AddTryout(second));
    fixture.source.Follow(fixture.game.world.Get());
    second.Follow(other.world.Get());
    view.Choose(EditorWorldChoice::Tryout, 1);

    second.Release(*other.world);
    fixture.source.Release(*fixture.game.world);
    fixture.source.Follow(nextMap.world.Get());
    CHECK(view.Choice() == EditorWorldChoice::Tryout && view.ShownPlayer() == 1);
    second.Follow(otherNextMap.world.Get());
    CHECK(view.Choice() == EditorWorldChoice::Tryout &&
          view.GetWorld() == otherNextMap.world.Get());

    // 고른 게임이 끝나면 푼다.
    second.Follow(nullptr);
    CHECK(view.Choice() == EditorWorldChoice::Auto && view.ShownPlayer() == 0);
    // fixture가 nextMap보다 늦게 사라진다.
    fixture.source.Follow(nullptr);
}

} // namespace tryout_world_source_tests_file
#endif
