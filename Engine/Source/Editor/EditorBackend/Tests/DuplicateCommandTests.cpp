#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/ActorDuplicatePlan.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/LightBake/LightBakePortalComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 복제할 것을 나누는 함수와 복제 명령의 시험이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md
// 61.3절): 까닭마다의 거부, 함께 고른 일부, 차례, 선택과 기록, 거부와 되돌리기, 할당 실패.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace duplicate_command_tests_file {

using editor::ActorDuplicateOptions;
using editor::ActorDuplicatePlan;
using editor::ActorDuplicateRefusal;
using editor::AnyRevision;
using editor::CommandHeader;
using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::PlanActorDuplicate;
using editor::SelectionMode;
using editor::TransactionHistory;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr usize MaxLinks = 8;
constexpr Vec3d CopyOffset(10.0, 10.0, 0.0);

// part가 owner의 일부다.
struct PartLink {
    ObjectHandle owner{};
    ObjectHandle part{};
};

struct LinkTable {
    PartLink links[MaxLinks];
    usize count = 0;
    // 이 Actor는 일부를 말하지 못한다.
    ObjectHandle failing{};
};

LinkTable g_links;

// 일부를 가질 수 있는 Actor다.
class LinkedActor : public Actor {
    ROCKS_NATIVE_TYPE(LinkedActor, Actor, 0x4be07d19a3c562f8ull, 0x86d1f3027ba94ce5ull)

public:
    explicit LinkedActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    Result<void> AppendDuplicateParts(Array<ObjectHandle>& out) const noexcept override {
        if (Handle() == g_links.failing) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        for (usize index = 0; index < g_links.count; ++index) {
            if (g_links.links[index].owner != Handle()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(g_links.links[index].part); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }
};

// 혼자서는 복제할 수 없는 Actor다.
class RefusingActor final : public LinkedActor {
    ROCKS_NATIVE_TYPE(RefusingActor, LinkedActor, 0xd3582c9e60f71ba4ull, 0xa97e14b8c5d2036full)

public:
    explicit RefusingActor(Allocator& allocator) noexcept : LinkedActor(allocator) {
    }

    bool CanBeDuplicated() const noexcept override {
        return false;
    }
};

// 편집 World 하나와 그 문서, 명령이다(소멸: 표 해제 → 문서 → World → 등록).
struct Fixture {
    explicit Fixture(Allocator& memory, uint64 context = 1) noexcept
        : allocator(memory), types(memory), modules(types, memory), documents(memory),
          commands(memory, documents), structure(memory, documents) {
        g_links = {};
        registered = RegisterWorldTypes(modules).IsOk();
        Register<LinkedActor>();
        Register<RefusingActor>();
        WorldDesc desc;
        desc.name = "DuplicateCommand";
        desc.context = {0x44555043ull, context};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(memory, memory, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        if (started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        while (tokenCount > 0) {
            CHECK(types.Unregister(tokens[--tokenCount]).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
        g_links = {};
    }

    template <class T>
    void Register() noexcept {
        auto token = RegisterNativeClass<T>(types);
        registered = registered && token.IsOk();
        if (token) {
            tokens[tokenCount++] = token.Value();
        }
    }

    bool Start() noexcept {
        started = registered && world && document && world->Initialize().IsOk() &&
                  document->Start().IsOk() && documents.Register(*document).IsOk();
        return started;
    }

    CommandHeader Header(uint64 revision = AnyRevision) noexcept {
        CommandHeader header;
        header.requestId = ++requests;
        header.document = document->Id();
        header.expectedRevision = revision;
        return header;
    }

    template <class T = LinkedActor>
    ObjectHandle Spawn(const Vec3d& location = {}, bool transient = false) noexcept {
        SpawnParams params;
        params.transient = transient;
        auto actor = world->SpawnActor<T>(params);
        if (!actor) {
            return {};
        }

        auto root = world->AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        auto set = world->With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        });
        auto placed =
            world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                return scene.SetRelativeLocation(location);
            });
        return set && placed ? actor.Value() : ObjectHandle{};
    }

    // prefab 인스턴스의 Actor와 같은 표시(외부 장부 칸)가 있는 Actor다.
    ObjectHandle SpawnLedgered() noexcept {
        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return {};
        }

        auto actor = context.Value()->Create<Actor>(ObjectTypeIdOf<LinkedActor>());
        if (!actor) {
            return {};
        }

        const ObjectHandle roots[] = {actor.Value()};
        RootRef<Object> held[1];
        if (!context.Value()->Commit(roots, held)) {
            return {};
        }

        const Guid ids[] = {Guid{0xD0, 1}};
        ActorAdoptGroup group;
        group.actorCount = 1;
        group.ledgerEntry = 3;
        ActorAdoptOptions options;
        options.entityIds = ids;
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        return world->AdoptActors(held, options) ? roots[0] : ObjectHandle{};
    }

    static void Link(ObjectHandle owner, ObjectHandle part) noexcept {
        g_links.links[g_links.count++] = PartLink{owner, part};
    }

    CommandResult Duplicate(Span<const ObjectHandle> actors, Array<ObjectHandle>& copies,
                            bool select = true) noexcept {
        return structure.DuplicateActors(Header(), actors, {.offset = CopyOffset}, select, copies);
    }

    bool Select(Span<const ObjectHandle> objects) noexcept {
        return commands.Select(Header(), {SelectionMode::Replace, objects}).IsSuccess();
    }

    usize ActorCount() noexcept {
        usize count = 0;
        world->ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world->IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    }

    Vec3d Location(ObjectHandle actor) noexcept {
        Vec3d location{};
        auto root =
            world->With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (root) {
            (void)world->With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
                location = scene.WorldLocation();
            });
        }

        return location;
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken tokens[2] = {};
    usize tokenCount = 0;
    bool registered = false;
    bool started = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    uint64 requests = 0;
};

bool SameHandles(Span<const ObjectHandle> found,
                 std::initializer_list<ObjectHandle> expected) noexcept {
    if (found.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const ObjectHandle handle : expected) {
        if (found[index++] != handle) {
            return false;
        }
    }

    return true;
}

bool SameSpans(Span<const ObjectHandle> left, Span<const ObjectHandle> right) noexcept {
    bool same = left.Size() == right.Size();
    for (usize index = 0; same && index < left.Size(); ++index) {
        same = left[index] == right[index];
    }

    return same;
}

bool Refuses(const ActorDuplicatePlan& plan, usize index, ObjectHandle actor,
             ActorDuplicateRefusal reason) noexcept {
    return index < plan.refused.Size() && plan.refused[index].actor == actor &&
           plan.refused[index].reason == reason;
}

} // namespace

// 까닭마다 거부하고 나머지는 고른 차례로 남는다. 같은 Actor는 한 번만 든다.
TEST(ActorDuplicatePlan_SplitsByReason) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(world.BindActorLedger([](ObjectHandle, uint32, uint32, void*) noexcept {}, nullptr));
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    const ObjectHandle refusing = fixture.Spawn<RefusingActor>();
    const ObjectHandle passing = fixture.Spawn({}, true);
    const ObjectHandle ledgered = fixture.SpawnLedgered();
    const ObjectHandle settings = world.WorldSettingsActor();
    REQUIRE(!first.IsNull() && !second.IsNull() && !refusing.IsNull() && !passing.IsNull() &&
            !ledgered.IsNull());

    ActorDuplicatePlan plan(allocator);
    const ObjectHandle chosen[] = {refusing, second,   passing, first,    second,
                                   ledgered, settings, first,   refusing, passing};
    REQUIRE(PlanActorDuplicate(world, chosen, plan));
    CHECK(SameHandles(plan.actors.View(), {second, first}));
    CHECK(plan.refused.Size() == 4);
    CHECK(Refuses(plan, 0, refusing, ActorDuplicateRefusal::ClassRefuses));
    CHECK(Refuses(plan, 1, passing, ActorDuplicateRefusal::Transient));
    CHECK(Refuses(plan, 2, ledgered, ActorDuplicateRefusal::PrefabInstance));
    CHECK(Refuses(plan, 3, settings, ActorDuplicateRefusal::ClassRefuses));

    // 앞의 결과는 남지 않는다.
    REQUIRE(PlanActorDuplicate(world, {}, plan));
    CHECK(plan.actors.IsEmpty() && plan.refused.IsEmpty());
    world.UnbindActorLedger();
}

// 함께 고른 Actor의 일부는 복제할 것이다. 일부의 일부도 그렇고, 차례는 상관없다.
TEST(ActorDuplicatePlan_KeepsPartsOfChosenOwners) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle owner = fixture.Spawn();
    const ObjectHandle part = fixture.Spawn<RefusingActor>();
    const ObjectHandle inner = fixture.Spawn<RefusingActor>();
    const ObjectHandle stray = fixture.Spawn<RefusingActor>();
    REQUIRE(!owner.IsNull() && !part.IsNull() && !inner.IsNull() && !stray.IsNull());
    fixture.Link(owner, part);
    fixture.Link(part, inner);

    ActorDuplicatePlan plan(allocator);
    const ObjectHandle together[] = {inner, stray, owner};
    REQUIRE(PlanActorDuplicate(*fixture.world, together, plan));
    CHECK(SameHandles(plan.actors.View(), {inner, owner}));
    REQUIRE(plan.refused.Size() == 1);
    CHECK(Refuses(plan, 0, stray, ActorDuplicateRefusal::ClassRefuses));
    // 나눈 것은 그대로 복제할 수 있다.
    Array<ObjectHandle> copies(allocator);
    CHECK(fixture.Duplicate(plan.actors.View(), copies).IsSuccess());
    CHECK(copies.Size() == 2);

    // 주인 없이 고른 일부는 못 한다. 주인이 스스로 못 하는 것이어도 그렇다.
    const ObjectHandle apart[] = {part, inner};
    REQUIRE(PlanActorDuplicate(*fixture.world, apart, plan));
    CHECK(plan.actors.IsEmpty());
    CHECK(plan.refused.Size() == 2);
}

// 일부를 복제할 수 없으면 주인도 못 한다. 못 하는 주인의 일부는 혼자 고른 것과 같다.
TEST(ActorDuplicatePlan_RefusesOwnersOfRefusedParts) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    REQUIRE(world.BindActorLedger([](ObjectHandle, uint32, uint32, void*) noexcept {}, nullptr));
    const ObjectHandle owner = fixture.Spawn();
    const ObjectHandle part = fixture.Spawn<RefusingActor>();
    const ObjectHandle passing = fixture.Spawn({}, true);
    const ObjectHandle other = fixture.Spawn();
    const ObjectHandle ledgered = fixture.SpawnLedgered();
    REQUIRE(!owner.IsNull() && !part.IsNull() && !passing.IsNull() && !other.IsNull() &&
            !ledgered.IsNull());
    fixture.Link(owner, part);
    fixture.Link(part, passing);
    fixture.Link(other, ledgered);

    ActorDuplicatePlan plan(allocator);
    const ObjectHandle chosen[] = {part, owner, other};
    REQUIRE(PlanActorDuplicate(world, chosen, plan));
    CHECK(plan.actors.IsEmpty());
    CHECK(plan.refused.Size() == 3);
    CHECK(Refuses(plan, 0, part, ActorDuplicateRefusal::ClassRefuses));
    CHECK(Refuses(plan, 1, owner, ActorDuplicateRefusal::Transient));
    CHECK(Refuses(plan, 2, other, ActorDuplicateRefusal::PrefabInstance));
    world.UnbindActorLedger();
}

// 서로가 일부인 데이터에서도 끝난다. 읽지 못하면 결과를 비운다.
TEST(ActorDuplicatePlan_BadDataAndErrors) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle first = fixture.Spawn();
    const ObjectHandle second = fixture.Spawn();
    const ObjectHandle gone = fixture.Spawn();
    REQUIRE(!first.IsNull() && !second.IsNull() && !gone.IsNull());
    fixture.Link(first, second);
    fixture.Link(second, first);
    ActorDuplicatePlan plan(allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(PlanActorDuplicate(world, both, plan));
    CHECK(plan.actors.Size() == 2);
    // 잘못된 데이터는 명령이 거부한다.
    Array<ObjectHandle> copies(allocator);
    CHECK(fixture.Duplicate(both, copies).status == CommandStatus::Failed);
    CHECK(copies.IsEmpty());

    g_links.failing = second;
    auto failed = PlanActorDuplicate(world, both, plan);
    CHECK(!failed && failed.Error() == ErrorCode::TypeMismatch);
    CHECK(plan.actors.IsEmpty() && plan.refused.IsEmpty());
    g_links.failing = {};

    REQUIRE(world.DestroyActor(gone));
    const ObjectHandle dead[] = {first, gone};
    CHECK(!PlanActorDuplicate(world, dead, plan));
    CHECK(plan.actors.IsEmpty() && plan.refused.IsEmpty());
    CHECK(!PlanActorDuplicate(world, Span<const ObjectHandle>(&g_links.failing, 1), plan));
}

// 사본은 고른 차례이고 선택이 된다. undo 하나가 사본과 선택을 함께 되돌리고 redo가 같은 사본을
// 되살린다.
TEST(WorldCommands_DuplicateSelectUndo) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn(Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle second = fixture.Spawn(Vec3d(2.0, 0.0, 0.0));
    const ObjectHandle chosen[] = {second, first};
    REQUIRE(fixture.Select(chosen));
    const usize count = fixture.ActorCount();
    const usize before = fixture.History().UndoCount();

    Array<ObjectHandle> copies(allocator);
    const uint64 revision = fixture.document->Revision();
    const CommandResult made = fixture.structure.DuplicateActors(
        fixture.Header(revision), chosen, {.offset = CopyOffset}, true, copies);
    REQUIRE(made.IsSuccess() && copies.Size() == 2);
    CHECK(made.revision == fixture.document->Revision() && made.revision > revision);
    CHECK(made.selection.added == 2 && made.selection.removed == 2);
    CHECK((fixture.Location(copies[0]) == Vec3d(12.0, 10.0, 0.0)));
    CHECK((fixture.Location(copies[1]) == Vec3d(11.0, 10.0, 0.0)));
    CHECK(SameSpans(fixture.document->Selection().Elements(), copies.View()));
    CHECK(fixture.ActorCount() == count + 2);
    CHECK(fixture.History().UndoCount() == before + 1 && !fixture.History().IsOpen());
    CHECK(fixture.History().NextUndoTitle() == StringView("Duplicate Actors"));

    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(fixture.ActorCount() == count);
    CHECK(SameHandles(fixture.document->Selection().Elements(), {second, first}));
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(fixture.ActorCount() == count + 2);
    CHECK(SameSpans(fixture.document->Selection().Elements(), copies.View()));

    // 고르지 않으면 선택은 그대로다.
    REQUIRE(fixture.Select(chosen));
    REQUIRE(fixture.Duplicate(chosen, copies, false).IsSuccess());
    CHECK(SameHandles(fixture.document->Selection().Elements(), {second, first}));
}

// 거부와 실패는 World, 선택, 기록을 바꾸지 않고 사본 목록을 비운다.
TEST(WorldCommands_DuplicateRejections) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle refusing = fixture.Spawn<RefusingActor>();
    REQUIRE(!actor.IsNull() && !refusing.IsNull());
    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    const usize count = fixture.ActorCount();
    const usize before = fixture.History().UndoCount();
    const uint64 revision = fixture.document->Revision();
    Array<ObjectHandle> copies(allocator);
    const auto unchanged = [&]() noexcept {
        return copies.IsEmpty() && fixture.ActorCount() == count &&
               fixture.History().UndoCount() == before && !fixture.History().IsOpen() &&
               fixture.document->Revision() == revision &&
               SameHandles(fixture.document->Selection().Elements(), {actor});
    };
    // 앞의 사본 목록이 남지 않는지 보려고 늘 하나를 넣어 둔다.
    const auto run = [&](Span<const ObjectHandle> actors) noexcept {
        copies.Clear();
        CHECK(copies.TryPushBack(actor));
        return fixture.Duplicate(actors, copies);
    };

    const CommandResult none = run({});
    CHECK(none.status == CommandStatus::Rejected && none.issue == CommandIssue::NoTargets);
    CHECK(unchanged());

    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    REQUIRE(root);
    const ObjectHandle component[] = {actor, root.Value()};
    const CommandResult wrong = run(component);
    CHECK(wrong.status == CommandStatus::Rejected && wrong.issue == CommandIssue::InvalidTarget &&
          wrong.targetIndex == 1);
    CHECK(unchanged());

    const ObjectHandle mixed[] = {actor, refusing};
    const CommandResult refused = run(mixed);
    CHECK(refused.status == CommandStatus::Failed && refused.error == ErrorCode::Unsupported);
    CHECK(unchanged());

    const ObjectHandle twice[] = {actor, actor};
    CHECK(run(twice).status == CommandStatus::Failed);
    CHECK(unchanged());

    CHECK(fixture.structure.DuplicateActors(fixture.Header(revision + 5), one, {}, true, copies)
              .status == CommandStatus::Conflict);
    CHECK(unchanged());

    CommandHeader unknown = fixture.Header();
    unknown.document = {};
    CHECK(fixture.structure.DuplicateActors(unknown, one, {}, true, copies).status ==
          CommandStatus::Rejected);
    CHECK(unchanged());

    // 다른 끌기가 문서를 잡고 있는 동안에는 받지 않는다.
    REQUIRE(fixture.History().BeginExclusiveInteraction().IsOk());
    const CommandResult busy = run(one);
    CHECK(busy.status == CommandStatus::Rejected && busy.issue == CommandIssue::Busy);
    fixture.History().EndExclusiveInteraction();
    CHECK(unchanged());
}

// 열린 묶음 안의 복제는 그 묶음의 기록에 든다. 실패해도 묶음은 열린 채이고, 묶음을 취소하면
// 사본과 선택이 함께 되돌아온다.
TEST(WorldCommands_DuplicateInsideTransaction) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle refusing = fixture.Spawn<RefusingActor>();
    const ObjectHandle one[] = {actor};
    REQUIRE(fixture.Select(one));
    const usize count = fixture.ActorCount();
    const usize before = fixture.History().UndoCount();

    auto begun = fixture.commands.BeginTransaction(fixture.Header(), "Outer");
    REQUIRE(begun.IsSuccess());
    CommandHeader inside = fixture.Header();
    inside.transactionId = begun.transactionId;
    Array<ObjectHandle> copies(allocator);
    REQUIRE(fixture.structure.DuplicateActors(inside, one, {}, true, copies).IsSuccess());
    const ObjectHandle copy = copies[0];
    CHECK(fixture.History().IsOpen() && fixture.History().Depth() == 1);

    const ObjectHandle mixed[] = {copy, refusing};
    CHECK(fixture.structure.DuplicateActors(inside, mixed, {}, true, copies).status ==
          CommandStatus::Failed);
    CHECK(copies.IsEmpty());
    CHECK(fixture.History().IsOpen() && fixture.History().Depth() == 1);
    CHECK(fixture.ActorCount() == count + 1);
    CHECK(SameHandles(fixture.document->Selection().Elements(), {copy}));

    REQUIRE(fixture.commands.CancelTransaction(inside).IsSuccess());
    CHECK(fixture.ActorCount() == count);
    CHECK(fixture.History().UndoCount() == before);
    CHECK(SameHandles(fixture.document->Selection().Elements(), {actor}));
}

// 컴포넌트의 사본은 고른 차례이고 주인과 함께 고른 것이 된다. 기록 이름은 수에 따라 다르다.
TEST(WorldCommands_DuplicateComponentsSelectUndo) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn();
    auto first = world.AddComponent<SceneComponent>(actor);
    auto second = world.AddComponent<SceneComponent>(actor);
    REQUIRE(first && second);
    const ObjectHandle chosen[] = {actor, second.Value(), first.Value()};
    REQUIRE(fixture.Select(chosen));
    const usize before = fixture.History().UndoCount();
    const auto componentCount = [&]() noexcept {
        auto count = world.GetComponents(actor, {});
        return count ? count.Value() : 0;
    };
    const usize count = componentCount();

    Array<ObjectHandle> copies(allocator);
    const ObjectHandle components[] = {second.Value(), first.Value()};
    const CommandResult made =
        fixture.structure.DuplicateComponents(fixture.Header(), components, true, copies);
    REQUIRE(made.IsSuccess() && copies.Size() == 2);
    CHECK(made.created == copies[0]);
    CHECK(made.revision == fixture.document->Revision());
    CHECK(SameHandles(fixture.document->Selection().Elements(), {actor, copies[0], copies[1]}));
    CHECK(componentCount() == count + 2);
    CHECK(fixture.History().UndoCount() == before + 1 && !fixture.History().IsOpen());
    CHECK(fixture.History().NextUndoTitle() == StringView("Duplicate Components"));
    REQUIRE(fixture.commands.Undo(fixture.Header()).IsSuccess());
    CHECK(componentCount() == count);
    CHECK(SameSpans(fixture.document->Selection().Elements(), chosen));
    REQUIRE(fixture.commands.Redo(fixture.Header()).IsSuccess());
    CHECK(SameHandles(fixture.document->Selection().Elements(), {actor, copies[0], copies[1]}));

    // 하나이고 고르지 않으면 선택은 그대로다.
    REQUIRE(fixture.Select(chosen));
    const ObjectHandle one[] = {first.Value()};
    REQUIRE(
        fixture.structure.DuplicateComponents(fixture.Header(), one, false, copies).IsSuccess());
    CHECK(copies.Size() == 1);
    CHECK(SameSpans(fixture.document->Selection().Elements(), chosen));
    CHECK(fixture.History().NextUndoTitle() == StringView("Duplicate Component"));
}

// 거부와 실패는 World, 선택, 기록을 바꾸지 않고 사본 목록을 비운다.
TEST(WorldCommands_DuplicateComponentsRejections) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    const ObjectHandle actor = fixture.Spawn();
    const ObjectHandle other = fixture.Spawn();
    auto good = world.AddComponent<SceneComponent>(actor);
    // 더하기 목록에 나오지 않는 타입이다.
    auto hidden = world.AddComponent<LightBakePortalComponent>(actor);
    auto stranger = world.AddComponent<SceneComponent>(other);
    auto inSettings = world.AddComponent<SceneComponent>(world.WorldSettingsActor());
    REQUIRE(good && hidden && stranger && inSettings);
    const ObjectHandle chosen[] = {actor, good.Value()};
    REQUIRE(fixture.Select(chosen));
    const usize before = fixture.History().UndoCount();
    const uint64 revision = fixture.document->Revision();
    auto count = world.GetComponents(actor, {});
    REQUIRE(count);
    Array<ObjectHandle> copies(allocator);
    // 앞의 사본 목록이 남지 않는지 보려고 늘 하나를 넣어 둔다.
    const auto run = [&](Span<const ObjectHandle> components, uint64 expected) noexcept {
        copies.Clear();
        CHECK(copies.TryPushBack(actor));
        const CommandResult result = fixture.structure.DuplicateComponents(
            fixture.Header(expected), components, true, copies);
        CHECK(world.Settle());
        CHECK(copies.IsEmpty() && result.created.IsNull());
        CHECK(world.GetComponents(actor, {}).Value() == count.Value());
        CHECK(fixture.History().UndoCount() == before && !fixture.History().IsOpen());
        CHECK(fixture.document->Revision() == revision);
        CHECK(SameSpans(fixture.document->Selection().Elements(), chosen));
        return result;
    };
    const auto rejects = [&](Span<const ObjectHandle> components, CommandIssue issue) noexcept {
        const CommandResult result = run(components, revision);
        CHECK(result.status == CommandStatus::Rejected && result.issue == issue);
        return result.targetIndex;
    };
    rejects({}, CommandIssue::NoTargets);
    const ObjectHandle withActor[] = {good.Value(), actor};
    CHECK(rejects(withActor, CommandIssue::InvalidTarget) == 1);
    const ObjectHandle twoOwners[] = {good.Value(), stranger.Value()};
    CHECK(rejects(twoOwners, CommandIssue::InvalidTarget) == 1);
    const ObjectHandle settings[] = {inSettings.Value()};
    CHECK(rejects(settings, CommandIssue::InvalidTarget) == 0);

    const ObjectHandle mixed[] = {good.Value(), hidden.Value()};
    const CommandResult refused = run(mixed, revision);
    CHECK(refused.status == CommandStatus::Failed && refused.error == ErrorCode::Unsupported);
    const ObjectHandle twice[] = {good.Value(), good.Value()};
    CHECK(run(twice, revision).status == CommandStatus::Failed);
    const ObjectHandle one[] = {good.Value()};
    CHECK(run(one, revision + 5).status == CommandStatus::Conflict);
}

// 할당이 어디서 실패하든 사본이 남지 않고 선택과 기록이 그대로다. 묶음 안이면 묶음을 취소한 뒤
// 그렇다. 사본을 만든 뒤 고르기에서 실패하는 회차가 있어야 한다.
TEST(WorldCommands_DuplicateAllocationFailures) {
    for (const bool nested : {false, true}) {
        SystemAllocator system;
        test::NFailAllocator failing(system);
        uint32 failures = 0;
        uint32 leftInside = 0;
        for (uint64 attempt = 1;; ++attempt) {
            Fixture fixture(failing, attempt);
            REQUIRE(fixture.Start());
            const ObjectHandle first = fixture.Spawn();
            const ObjectHandle second = fixture.Spawn();
            const ObjectHandle chosen[] = {second, first};
            REQUIRE(fixture.Select(chosen));
            const usize count = fixture.ActorCount();
            const usize before = fixture.History().UndoCount();
            CommandHeader header = fixture.Header();
            if (nested) {
                auto begun = fixture.commands.BeginTransaction(header, "Outer");
                REQUIRE(begun.IsSuccess());
                header = fixture.Header();
                header.transactionId = begun.transactionId;
            }

            Array<ObjectHandle> copies(failing);
            failing.FailOnAttempt(attempt);
            const CommandResult made =
                fixture.structure.DuplicateActors(header, chosen, {}, true, copies);
            const bool failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!failed) {
                CHECK(made.IsSuccess() && copies.Size() == 2);
                break;
            }

            ++failures;
            if (made.IsSuccess()) {
                // 로그처럼 없어도 되는 할당의 실패다.
                CHECK(copies.Size() == 2);
                continue;
            }

            CHECK(copies.IsEmpty());
            if (nested) {
                leftInside += fixture.ActorCount() != count ? 1 : 0;
                REQUIRE(fixture.commands.CancelTransaction(header).IsSuccess());
            }

            CHECK(fixture.ActorCount() == count);
            CHECK(fixture.History().UndoCount() == before && !fixture.History().IsOpen());
            CHECK(SameHandles(fixture.document->Selection().Elements(), {second, first}));
        }

        CHECK(failures > 0);
        CHECK((leftInside > 0) == nested);
    }
}

} // namespace duplicate_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
