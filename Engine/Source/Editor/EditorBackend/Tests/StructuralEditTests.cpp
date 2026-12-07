#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// World 구조 기록 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3c c2·
// c2 리뷰): SpawnActorRecorded·DestroyActorsRecorded의 undo·redo 왕복(같은 handle·Level 순서·Entity
// ID), 들어오는 강한 참조와 루트 사이 참조 끊기, 부착 규칙, 통지 목록, 스냅샷 예산, 기록부 전체
// 덮개·import 고정·부분 되살리기, 오류.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace structural_edit_tests_file {

using editor::DestroyActorsRecorded;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionLimits;
using editor::TransactionListener;
using editor::TransactionScope;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class EditActor final : public Actor {
    ROCKS_NATIVE_TYPE(EditActor, Actor, 0x6b2e94d1c7a03f58ull, 0xa41f7c09e3d25b86ull)

public:
    explicit EditActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// World 장부 밖의 객체다(지운 Actor만 강하게 가리키는 바깥 대상 — import 고정 시험).
class LooseThing final : public Object {
    ROCKS_NATIVE_TYPE(LooseThing, Object, 0x2f8d61c4a95e07b3ull, 0xc7a3e0b51d4f9628ull)
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록).
struct Fixture {
    explicit Fixture(WorldKind kind = WorldKind::Editor, TransactionLimits limits = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<EditActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        auto loose = RegisterNativeClass<LooseThing>(types);
        registered = registered && loose.IsOk();
        if (loose) {
            looseToken = loose.Value();
            hasLooseToken = true;
        }

        WorldDesc desc;
        desc.name = "StructuralEdit";
        desc.context = {0x53454454ull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<RegistryEditing>::TryMake(allocator, allocator, world->Objects(),
                                                        world->Access(), limits);
        if (made) {
            editing = Move(made.Value());
        }
    }

    ~Fixture() {
        editing.Reset();
        world.Reset();
        if (hasLooseToken) {
            CHECK(types.Unregister(looseToken).IsOk());
        }

        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && editing && world->Initialize().IsOk() &&
               editing->Start().IsOk();
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = world->Objects().InspectLifecycle(world->Access(), handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // 영구 Level의 Actor 배열이다.
    bool Actors(Array<ObjectHandle>& out) noexcept {
        out.Clear();
        auto copied = world->With<Level>(world->PersistentLevel(), [&](Level& value) noexcept {
            return out.TryAppend(value.Actors());
        });
        return copied.IsOk();
    }

    bool ActorsAre(std::initializer_list<ObjectHandle> expected) noexcept {
        Array<ObjectHandle> actors(allocator);
        if (!Actors(actors) || actors.Size() != expected.size()) {
            return false;
        }

        usize index = 0;
        for (const ObjectHandle handle : expected) {
            if (!(actors[index++] == handle)) {
                return false;
            }
        }

        return true;
    }

    // probe의 강한 참조를 target으로 둔다(기록 없이 — Registry 직접).
    bool Point(ObjectHandle probe, ObjectHandle target) noexcept {
        auto set = world->With<ReferenceProbeComponent>(
            probe, [&](ReferenceProbeComponent& value) noexcept {
                return world->Objects().SetReference(world->Access(), probe, value.strong, target);
            });
        return set.IsOk();
    }

    // probe의 강한 참조를 기록되는 편집으로 바꾼다(열린 Transaction의 참조 기록이 옛 대상을 쥔다).
    bool EditPoint(ObjectHandle probe, ObjectHandle target) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("strong"), path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = target;
        const ObjectHandle objects[] = {probe};
        auto edited = EditField(world->Objects(), world->Access(), objects, path.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    ObjectHandle Pointed(ObjectHandle probe) noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    TypeRegistrationToken looseToken;
    bool hasToken = false;
    bool hasLooseToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
};

// 적용 통지의 되살린·없앤 수를 받는다.
class EventProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::UndoApplied ||
            event.kind == TransactionEventKind::RedoApplied) {
            revived = event.revived.Size();
            removed = event.removed.Size();
            first = event.revived.IsEmpty()
                        ? (event.removed.IsEmpty() ? ObjectHandle{} : event.removed[0])
                        : event.revived[0];
        }
    }

    usize revived = 0;
    usize removed = 0;
    ObjectHandle first{};
};

} // namespace

// Spawn 기록: undo가 Actor와 같은 Transaction에서 더한 Component까지 없애 슬롯을 붙잡고, redo가
// 같은 handle로 되살린다(여러 번 왕복).
TEST(StructuralEdit_SpawnUndoRedoKeepsHandles) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto first = world.SpawnActor<EditActor>();
    REQUIRE(first);
    ObjectHandle actor{};
    ObjectHandle part{};
    {
        TransactionScope scope(history, "Add Actor");
        auto spawned = SpawnActorRecorded<EditActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
        auto added = world.AddComponent<SceneComponent>(actor);
        REQUIRE(added);
        part = added.Value();
    }

    REQUIRE(history.UndoCount() == 1);
    CHECK(fixture.ActorsAre({first.Value(), actor}));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(!fixture.IsAlive(actor) && !fixture.IsAlive(part));
        CHECK(world.Objects().Stats().heldSlots == 2);
        CHECK(fixture.ActorsAre({first.Value()}));
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralApplied == 1);
        CHECK(fixture.IsAlive(actor) && fixture.IsAlive(part));
        CHECK(world.Objects().Stats().heldSlots == 0);
        CHECK(fixture.ActorsAre({first.Value(), actor}));
    }
}

// 삭제 기록: 여러 Actor를 지우고 undo하면 같은 handle·Entity ID·Level 순서로 돌아오고, redo는 다시
// 지운다.
TEST(StructuralEdit_DeleteRestoresOrderAndIdentity) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto a = world.SpawnActor<EditActor>();
    auto b = world.SpawnActor<EditActor>();
    auto c = world.SpawnActor<EditActor>();
    auto d = world.SpawnActor<EditActor>();
    REQUIRE(a && b && c && d);
    auto part = world.AddComponent<SceneComponent>(c.Value());
    REQUIRE(part);
    const Guid entity = world.GetEntityId(c.Value());
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {d.Value(), b.Value(), c.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(fixture.ActorsAre({a.Value()}));
    CHECK(world.Objects().Stats().heldSlots == 4);
    CHECK(history.SnapshotBytes() > 0);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.ActorsAre({a.Value(), b.Value(), c.Value(), d.Value()}));
        CHECK(fixture.IsAlive(part.Value()));
        CHECK(world.GetEntityId(c.Value()) == entity);
        CHECK(world.Objects().Stats().heldSlots == 0);
        CHECK(history.SnapshotBytes() == 0);
        REQUIRE(history.Redo());
        CHECK(fixture.ActorsAre({a.Value()}));
        CHECK(!fixture.IsAlive(b.Value()) && !fixture.IsAlive(part.Value()));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.ActorsAre({a.Value(), b.Value(), c.Value(), d.Value()}));
}

// 바깥의 강한 참조는 null로 끊겨 기록되고 undo가 되살리며 redo가 다시 끊는다. weak 참조는 그대로
// 두어도 되살린 같은 handle로 풀린다. 부분 트리 안 참조(자기 Actor)는 끊지 않는다.
TEST(StructuralEdit_CutsOutsideReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    auto inside = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(outside && inside);
    REQUIRE(fixture.Point(outside.Value(), doomed.Value()));
    REQUIRE(fixture.Point(inside.Value(), doomed.Value()));
    {
        TransactionScope scope(history, "Delete Referenced");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    // 끊긴 대상은 기록의 고정에서 풀려 곧바로 회수된다(Actor와 probe).
    CHECK(fixture.Pointed(outside.Value()).IsNull());
    CHECK(world.Objects().Stats().heldSlots == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(outside.Value()) == doomed.Value());
    CHECK(fixture.Pointed(inside.Value()) == doomed.Value());
    REQUIRE(history.Redo());
    CHECK(fixture.Pointed(outside.Value()).IsNull() && !fixture.IsAlive(doomed.Value()));
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(outside.Value()) == doomed.Value());
}

// 함께 지우는 두 루트가 서로 가리키면 루트 사이 참조를 끊어 기록한다 — 먼저 되살리는 쪽의 스냅샷이
// 아직 붙잡힌 다른 루트를 가리키지 않아 되살리기가 되고, 값 단계가 참조를 되쓴다.
TEST(StructuralEdit_CutsReferencesBetweenRoots) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto left = world.SpawnActor<EditActor>();
    auto right = world.SpawnActor<EditActor>();
    REQUIRE(left && right);
    auto leftProbe = world.AddComponent<ReferenceProbeComponent>(left.Value());
    auto rightProbe = world.AddComponent<ReferenceProbeComponent>(right.Value());
    REQUIRE(leftProbe && rightProbe);
    REQUIRE(fixture.Point(leftProbe.Value(), right.Value()));
    REQUIRE(fixture.Point(rightProbe.Value(), left.Value()));
    {
        TransactionScope scope(history, "Delete Pair");
        const ObjectHandle roots[] = {left.Value(), right.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(fixture.ActorsAre({}));
    CHECK(world.Objects().Stats().heldSlots == 4);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0 && undone.Value().objects.failed == 0);
        CHECK(fixture.ActorsAre({left.Value(), right.Value()}));
        CHECK(fixture.Pointed(leftProbe.Value()) == right.Value());
        CHECK(fixture.Pointed(rightProbe.Value()) == left.Value());
        REQUIRE(history.Redo());
        CHECK(fixture.ActorsAre({}));
    }
}

// 부착: 바깥 부모에 붙은 Actor는 지우고 되살리면 다시 붙는다. 바깥 SceneComponent가 붙어 있는
// Actor는 c3 전까지 Unsupported이고 아무것도 바꾸지 않는다.
TEST(StructuralEdit_AttachmentRules) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto anchor = world.SpawnActor<EditActor>();
    auto rider = world.SpawnActor<EditActor>();
    REQUIRE(anchor && rider);
    auto mount = world.AddComponent<SceneComponent>(anchor.Value());
    auto seat = world.AddComponent<SceneComponent>(rider.Value());
    REQUIRE(mount && seat);
    REQUIRE(world.With<SceneComponent>(seat.Value(), [&](SceneComponent& value) noexcept {
        return value.AttachTo(mount.Value());
    }));
    auto parentOf = [&]() noexcept {
        auto parent = world.With<SceneComponent>(
            seat.Value(), [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    };

    {
        TransactionScope scope(history, "Delete Anchor");
        const ObjectHandle roots[] = {anchor.Value()};
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, roots)) == ErrorCode::Unsupported);
    }

    CHECK(fixture.IsAlive(anchor.Value()) && parentOf() == mount.Value());
    CHECK(history.UndoCount() == 0);
    {
        TransactionScope scope(history, "Delete Rider");
        const ObjectHandle roots[] = {rider.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.IsAlive(seat.Value()) && parentOf() == mount.Value());
}

// 통지 목록: undo·redo 통지가 그 적용에서 되살린·없앤 handle(Actor와 Component)을 싣는다.
TEST(StructuralEdit_EventsListObjects) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    REQUIRE(world.AddComponent<SceneComponent>(actor.Value()));
    EventProbe probe;
    REQUIRE(history.AddListener(probe));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.Undo());
    CHECK(probe.revived == 2 && probe.removed == 0 && probe.first == actor.Value());
    REQUIRE(history.Redo());
    CHECK(probe.revived == 0 && probe.removed == 2 && probe.first == actor.Value());
    history.RemoveListener(probe);
}

// 스냅샷 예산: 넘으면 다음 Transaction을 열 때 오래된 것부터 버리고 그 hold를 놓는다 — 지운 Actor의
// handle은 그때부터 StaleHandle이다.
TEST(StructuralEdit_SnapshotBudgetEvicts) {
    TransactionLimits limits;
    limits.maxSnapshotBytes = 1;
    Fixture fixture(WorldKind::Editor, limits);
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {actor.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(history.UndoCount() == 1 && history.SnapshotBytes() > 1);
    {
        TransactionScope scope(history, "Add");
        REQUIRE(SpawnActorRecorded<EditActor>(history, world));
    }

    CHECK(history.UndoCount() == 1 && history.SnapshotBytes() == 0);
    CHECK(world.Objects().Stats().heldSlots == 0);
    CHECK(ErrorOf(world.Objects().InspectLifecycle(world.Access(), actor.Value())) ==
          ErrorCode::StaleHandle);
}

// 열린 Transaction이 없으면 기록 없이 연산한다. 빈 목록·중복·파괴 대기는 InvalidArgument다.
TEST(StructuralEdit_WithoutTransactionAndArguments) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto spawned = SpawnActorRecorded<EditActor>(history, world);
    REQUIRE(spawned);
    CHECK(history.UndoCount() == 0);
    auto other = world.SpawnActor<EditActor>();
    REQUIRE(other);
    {
        TransactionScope scope(history, "Bad Arguments");
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, {})) == ErrorCode::InvalidArgument);
        const ObjectHandle twice[] = {other.Value(), other.Value()};
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, twice)) == ErrorCode::InvalidArgument);
    }

    const ObjectHandle roots[] = {spawned.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, roots));
    auto state = world.GetActorState(spawned.Value());
    CHECK(history.UndoCount() == 0 && state && state.Value() == ActorState::PendingDestroy);
    {
        TransactionScope scope(history, "Pending");
        CHECK(ErrorOf(DestroyActorsRecorded(history, world, roots)) == ErrorCode::InvalidArgument);
    }
}

// 게임 World는 Unsupported, 다른 Registry의 기록부는 InvalidArgument다.
TEST(StructuralEdit_RefusesGameWorldAndOtherRegistry) {
    Fixture game(WorldKind::Game);
    REQUIRE(game.Start());
    {
        TransactionScope scope(game.History(), "Game");
        CHECK(ErrorOf(SpawnActorRecorded<EditActor>(game.History(), *game.world)) ==
              ErrorCode::Unsupported);
    }

    Fixture editor;
    REQUIRE(editor.Start());
    auto actor = editor.world->SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(game.History(), "Other Registry");
        const ObjectHandle roots[] = {actor.Value()};
        CHECK(ErrorOf(DestroyActorsRecorded(game.History(), *editor.world, roots)) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(editor.IsAlive(actor.Value()));
}

// 다른 Transaction의 참조 기록이 지운 노드를 쥐어도 회수를 막지 않는다(기록부 전체 덮개 — c2 리뷰
// 상 1): 앞 Transaction이 probe 참조를 null로 바꿔 옛 대상(지울 Actor의 Component)을 기록하고, 뒤
// Transaction이 그 Actor를 지우면 슬롯이 붙잡히고 undo·redo가 왕복한다.
TEST(StructuralEdit_OtherTransactionPinDoesNotBlock) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto keeper = world.SpawnActor<EditActor>();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(keeper && doomed);
    auto outside = world.AddComponent<ReferenceProbeComponent>(keeper.Value());
    auto part = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(outside && part);
    REQUIRE(fixture.Point(outside.Value(), part.Value()));
    {
        TransactionScope scope(history, "Unpoint");
        REQUIRE(fixture.EditPoint(outside.Value(), ObjectHandle{}));
    }

    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    CHECK(world.Objects().Stats().heldSlots == 2);
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 0);
        CHECK(fixture.IsAlive(doomed.Value()) && fixture.IsAlive(part.Value()));
        REQUIRE(history.Undo());
        CHECK(fixture.Pointed(outside.Value()) == part.Value());
        REQUIRE(history.Redo());
        CHECK(fixture.Pointed(outside.Value()).IsNull());
        REQUIRE(history.Redo());
        CHECK(!fixture.IsAlive(doomed.Value()) && world.Objects().Stats().heldSlots == 2);
    }
}

// 스냅샷의 강한 import는 "없음" 동안 고정된다(c2 리뷰 상 2): 지운 Actor만 가리키던 장부 밖
// 객체가 회수되지 않아 undo가 같은 참조로 되살린다.
TEST(StructuralEdit_OutsideImportStaysAlive) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto doomed = world.SpawnActor<EditActor>();
    REQUIRE(doomed);
    auto probe = world.AddComponent<ReferenceProbeComponent>(doomed.Value());
    REQUIRE(probe);
    ObjectHandle loose{};
    {
        auto made = world.Objects().NewObject<Object>(world.Access(), NativeTypeIdOf<LooseThing>());
        REQUIRE(made);
        loose = made.Value().Handle();
        REQUIRE(fixture.Point(probe.Value(), loose));
    }

    REQUIRE(world.Objects().Collect(world.Access()));
    REQUIRE(fixture.IsAlive(loose));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle roots[] = {doomed.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(world.Objects().Collect(world.Access()));
    CHECK(fixture.IsAlive(loose));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 0);
    CHECK(fixture.Pointed(probe.Value()) == loose);
    REQUIRE(history.Redo());
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed(probe.Value()) == loose);
}

// 여러 루트 중 일부만 되살리면(그 Level이 없어짐) undo는 단계별 실패이고 되살린 것만 통지된다.
// 구조 단계는 늘 적용되므로 redo가 되살린 것을 다시 지우고 다음 undo가 다시 되살린다(c2 리뷰 중
// 3·4).
TEST(StructuralEdit_PartialRestoreThenRedo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto side = world.CreateLevel("Side");
    REQUIRE(side);
    SpawnParams onSide;
    onSide.level = side.Value();
    auto kept = world.SpawnActor<EditActor>();
    auto lost = world.SpawnActor<EditActor>(onSide);
    REQUIRE(kept && lost);
    EventProbe probe;
    REQUIRE(history.AddListener(probe));
    {
        TransactionScope scope(history, "Delete Both");
        const ObjectHandle roots[] = {kept.Value(), lost.Value()};
        REQUIRE(DestroyActorsRecorded(history, world, roots));
    }

    REQUIRE(world.DestroyLevel(side.Value()));
    REQUIRE(world.Settle());
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = history.Undo();
        REQUIRE(undone);
        CHECK(undone.Value().structuralFailed == 1);
        CHECK(fixture.IsAlive(kept.Value()) && !fixture.IsAlive(lost.Value()));
        CHECK(probe.revived == 1 && probe.first == kept.Value());
        CHECK(history.UndoCount() == 0 && history.RedoCount() == 1);
        auto redone = history.Redo();
        REQUIRE(redone);
        CHECK(redone.Value().structuralFailed == 0);
        CHECK(!fixture.IsAlive(kept.Value()));
        CHECK(probe.removed == 1 && probe.first == kept.Value());
    }

    history.RemoveListener(probe);
}

// Borrow 안(World::With 콜백)의 삭제는 회수할 수 없어 쓰기 전에 Busy다(c2 리뷰 중 6).
TEST(StructuralEdit_RefusesInsideBorrow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<EditActor>();
    REQUIRE(actor);
    {
        TransactionScope scope(history, "Delete Inside");
        const ObjectHandle roots[] = {actor.Value()};
        auto inside = world.With<Actor>(actor.Value(), [&](Actor&) noexcept {
            return ErrorOf(DestroyActorsRecorded(history, world, roots));
        });
        REQUIRE(inside);
        CHECK(inside.Value() == ErrorCode::Busy);
    }

    CHECK(fixture.IsAlive(actor.Value()) && history.UndoCount() == 0);
}

} // namespace structural_edit_tests_file

#endif
