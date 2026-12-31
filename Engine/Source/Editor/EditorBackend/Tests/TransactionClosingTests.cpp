#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CommandFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// Transaction 닫기 직전 통지 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 TC1 —
// 지형 TNR21): 통지 안의 값 편집·구조 기록이 같은 Transaction에 들고 undo가 함께 되돌림, 빈
// Transaction도 확정, 중첩 Begin/End, 같은 Transaction End·Cancel Busy, 부르지 않는 경로, 통지 중
// 제거·추가, 준비 구간 End·Cancel Busy, Limits.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace transaction_closing_tests_file {

using editor::AddComponentRecorded;
using editor::CopiedObject;
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionClosingListener;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionLimits;
using editor::TransactionListener;
using editor::TransactionScope;
using world_fixture::CommandProbeComponent;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double ClosingFrameSeconds = 1.0 / 60.0;
// 시험 기록부 한도다(기본과 다른 값 — Limits가 만든 값을 돌려주는지 본다).
constexpr usize ClosingMaxTransactions = 7;
constexpr usize ClosingMaxBoxes = 300;
constexpr usize ClosingMaxSnapshotBytes = 4096;

template <class T>
ErrorCode ClosingErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 편집 World 하나와 그 Registry의 편집 기반이다(소멸: 편집 기반 → World → 등록). owner는 probe를
// 단 Actor, target은 probe가 가리킬 다른 Actor다.
struct ClosingFixture {
    explicit ClosingFixture(TransactionLimits limits = {}) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "TransactionClosing";
        desc.context = {0x434C4F53ull, 1u};
        desc.timeStep = {ClosingFrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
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

    ~ClosingFixture() {
        editing.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !editing || !world->Initialize() || !editing->Start()) {
            return false;
        }

        auto spawnedOwner = world->SpawnActor<Actor>();
        auto spawnedTarget = world->SpawnActor<Actor>();
        if (!spawnedOwner || !spawnedTarget) {
            return false;
        }

        owner = spawnedOwner.Value();
        target = spawnedTarget.Value();
        auto added = world->AddComponent<ReferenceProbeComponent>(owner);
        if (!added) {
            return false;
        }

        probe = added.Value();
        return true;
    }

    TransactionHistory& History() noexcept {
        return editing->History();
    }

    ObjectHandle Pointed() noexcept {
        auto read = world->With<ReferenceProbeComponent>(
            probe, [](ReferenceProbeComponent& value) noexcept { return value.strong.Handle(); });
        return read ? read.Value() : ObjectHandle{};
    }

    bool HasComponent(ObjectHandle actor, ObjectHandle component) noexcept {
        auto found = world->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle listed : value.Components()) {
                if (listed == component) {
                    return true;
                }
            }

            return false;
        });
        return found && found.Value();
    }

    // probe의 strong 필드 경로다.
    bool StrongPath(PropertyPathBuffer& path) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        return lease && ParsePropertyPath(lease.Value(), StringView("strong"), path);
    }

    // probe의 strong 참조를 기록되는 편집으로 value로 바꾼다.
    bool EditPoint(ObjectHandle value) noexcept {
        PropertyPathBuffer path;
        if (!StrongPath(path)) {
            return false;
        }

        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = value;
        const ObjectHandle objects[] = {probe};
        auto edited = EditField(world->Objects(), world->Access(), objects, path.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return edited && edited.Value().written == 1;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<RegistryEditing> editing;
    ObjectHandle owner{};
    ObjectHandle target{};
    ObjectHandle probe{};
};

// 통지에서 할 일과 본 것이다.
class ClosingProbe final : public TransactionClosingListener {
public:
    explicit ClosingProbe(ClosingFixture& owner) noexcept : fixture(owner) {
    }

    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override {
        ++calls;
        lastId = id;
        if (sequence != nullptr) {
            order = ++*sequence;
        }

        openInside = history.IsOpen() && history.OpenId() == id;
        touched.Clear();
        listed = history.CollectOpenObjects(touched).IsOk();
        copies.Clear();
        listed = history.CollectOpenCopies(copies).IsOk() && listed;
        probeEdited = history.HasOpenEdit(fixture.probe);
        targetEdited = history.HasOpenEdit(fixture.target);
        if (edit) {
            edited = fixture.EditPoint(fixture.target);
        }

        if (addComponent) {
            auto added = AddComponentRecorded<ReferenceProbeComponent>(history, *fixture.world,
                                                                       fixture.target);
            component = added ? added.Value() : ObjectHandle{};
        }

        if (nest) {
            auto nested = history.Begin("Nested");
            nestedBegin = ClosingErrorOf(nested);
            if (nested) {
                if (editInNest) {
                    edited = fixture.EditPoint(fixture.target);
                    nestedCancel = ClosingErrorOf(history.Cancel(nested.Value()));
                }

                nestedEnd = ClosingErrorOf(history.End(nested.Value()));
            }
        }

        if (reenter) {
            endError = ClosingErrorOf(history.End(id));
            cancelError = ClosingErrorOf(history.Cancel(id));
        }

        if (removeSelf) {
            history.RemoveClosingListener(*this);
        }

        if (removeOther != nullptr) {
            history.RemoveClosingListener(*removeOther);
        }

        if (addOther != nullptr) {
            addedOther = ClosingErrorOf(history.AddClosingListener(*addOther));
        }
    }

    // source의 사본이다. 짝이 하나가 아니면 null이다.
    ObjectHandle CopyOf(ObjectHandle source) const noexcept {
        ObjectHandle found;
        usize count = 0;
        for (const CopiedObject& pair : copies) {
            if (pair.source == source) {
                found = pair.copy;
                ++count;
            }
        }

        return count == 1 ? found : ObjectHandle{};
    }

    bool Touched(ObjectHandle object) const noexcept {
        for (const ObjectHandle each : touched) {
            if (each == object) {
                return true;
            }
        }

        return false;
    }

    ClosingFixture& fixture;
    // 통지 때 CollectOpenObjects가 말한 것이다.
    Array<ObjectHandle> touched{fixture.allocator};
    // 통지 때 CollectOpenCopies가 말한 것이다.
    Array<CopiedObject> copies{fixture.allocator};
    bool listed = false;
    uint32 calls = 0;
    uint64 lastId = 0;
    bool openInside = false;
    // 통지 때 HasOpenEdit이 말한 것이다.
    bool probeEdited = false;
    bool targetEdited = false;
    bool edit = false;
    bool edited = false;
    bool addComponent = false;
    ObjectHandle component{};
    bool nest = false;
    bool editInNest = false;
    ErrorCode nestedBegin = ErrorCode::None;
    ErrorCode nestedCancel = ErrorCode::None;
    ErrorCode nestedEnd = ErrorCode::None;
    bool reenter = false;
    ErrorCode endError = ErrorCode::None;
    ErrorCode cancelError = ErrorCode::None;
    bool removeSelf = false;
    ClosingProbe* removeOther = nullptr;
    ClosingProbe* addOther = nullptr;
    // 부른 순서다(sequence가 있으면 그 값을 올려 order에 둔다).
    uint32* sequence = nullptr;
    uint32 order = 0;
    ErrorCode addedOther = ErrorCode::None;
};

// 구조 기록 통지(StepRecorded) 수를 센다.
class ClosingStepProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        steps += event.kind == TransactionEventKind::StepRecorded ? 1u : 0u;
    }

    uint32 steps = 0;
};

} // namespace

// HasOpenEdit은 열린 Transaction이 실제로 바꾼 객체만 참이다. 구조 단계와 빈 Transaction은 세지
// 않고, 닫힌 뒤에는 거짓이다.
TEST(TransactionClosing_TellsEditedObjects) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    REQUIRE(history.AddClosingListener(probe));
    CHECK(!history.HasOpenEdit(fixture.probe));
    {
        TransactionScope scope(history, "Empty");
    }
    CHECK(probe.calls == 1 && !probe.probeEdited);
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(fixture.EditPoint(fixture.target));
        CHECK(history.HasOpenEdit(fixture.probe));
    }
    CHECK(probe.calls == 2 && probe.probeEdited && !probe.targetEdited);
    CHECK(!history.HasOpenEdit(fixture.probe));
    {
        TransactionScope scope(history, "Structural");
        REQUIRE(
            AddComponentRecorded<ReferenceProbeComponent>(history, *fixture.world, fixture.target));
    }
    CHECK(probe.calls == 3 && !probe.probeEdited && !probe.targetEdited);
    history.RemoveClosingListener(probe);
}

// CollectOpenObjects는 값을 바꾼 객체와 구조 단계의 객체를 준다. 지운 Component는 소유 Actor로
// 안다.
TEST(TransactionClosing_ListsTouchedObjects) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    REQUIRE(history.AddClosingListener(probe));
    {
        TransactionScope scope(history, "Empty");
    }
    CHECK(probe.listed && probe.touched.IsEmpty());
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(fixture.EditPoint(fixture.target));
    }
    CHECK(probe.listed && probe.Touched(fixture.probe) && !probe.Touched(fixture.target));

    ObjectHandle spawned;
    {
        TransactionScope scope(history, "Spawn");
        auto made = SpawnActorRecorded<Actor>(history, *fixture.world);
        REQUIRE(made);
        spawned = made.Value();
    }
    CHECK(probe.listed && probe.Touched(spawned) && !probe.Touched(fixture.owner));
    {
        TransactionScope scope(history, "Delete Component");
        REQUIRE(editor::DestroyComponentsRecorded(history, *fixture.world,
                                                  Span<const ObjectHandle>(&fixture.probe, 1)));
    }
    CHECK(probe.listed && probe.Touched(fixture.owner) && !probe.Touched(fixture.target));

    // 닫힌 뒤에는 아무것도 없다.
    Array<ObjectHandle> after(fixture.allocator);
    REQUIRE(history.CollectOpenObjects(after));
    CHECK(after.IsEmpty());
    history.RemoveClosingListener(probe);
}

// 복제한 액터와 컴포넌트의 짝을 닫기 전까지 준다. 사본의 사본은 사본이 원본이다. 기록 없는 복제와
// 닫힌 뒤, 다음 Transaction에는 없다.
TEST(TransactionClosing_ListsCopies) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    World& world = *fixture.world;
    ClosingProbe probe(fixture);
    REQUIRE(history.AddClosingListener(probe));
    const auto duplicate = [&](ObjectHandle source) noexcept {
        ObjectHandle copy;
        CHECK(editor::DuplicateActorsRecorded(history, world, Span<const ObjectHandle>(&source, 1),
                                              {}, Span<ObjectHandle>(&copy, 1)));
        return copy;
    };
    ObjectHandle first;
    ObjectHandle second;
    ObjectHandle part;
    {
        TransactionScope scope(history, "Duplicate");
        first = duplicate(fixture.owner);
        second = duplicate(first);
        REQUIRE(editor::DuplicateComponentsRecorded(history, world,
                                                    Span<const ObjectHandle>(&fixture.probe, 1),
                                                    Span<ObjectHandle>(&part, 1)));
        // 이미 있는 짝은 그대로 두고 더한다.
        CHECK(ClosingErrorOf(history.NoteCopies(Span<const ObjectHandle>(&first, 1), {})) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(probe.listed && !first.IsNull() && !second.IsNull() && !part.IsNull());
    CHECK(probe.CopyOf(fixture.owner) == first && probe.CopyOf(first) == second);
    usize probes = 0;
    bool hasPart = false;
    for (const CopiedObject& pair : probe.copies) {
        if (pair.source == fixture.probe) {
            ++probes;
            hasPart = hasPart || pair.copy == part;
            CHECK(fixture.HasComponent(first, pair.copy) || pair.copy == part);
        }
    }

    CHECK(probes == 2 && hasPart);
    Array<CopiedObject> after(fixture.allocator);
    CHECK(history.CollectOpenCopies(after) && after.IsEmpty());
    (void)duplicate(fixture.target);
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(fixture.EditPoint(fixture.target));
        CHECK(history.CollectOpenCopies(after) && after.IsEmpty());
    }

    CHECK(probe.listed && probe.copies.IsEmpty());
    history.RemoveClosingListener(probe);
}

// Follow 구독자는 먼저 등록해도 Write 구독자가 모두 끝난 뒤에 불리고, 그들이 쓴 것을 본다.
TEST(TransactionClosing_FollowRunsAfterWrite) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    uint32 sequence = 0;
    ClosingProbe follow(fixture);
    ClosingProbe first(fixture);
    ClosingProbe second(fixture);
    follow.sequence = &sequence;
    first.sequence = &sequence;
    second.sequence = &sequence;
    second.edit = true;
    REQUIRE(history.AddClosingListener(follow, editor::TransactionClosingOrder::Follow));
    REQUIRE(history.AddClosingListener(first));
    REQUIRE(history.AddClosingListener(second));
    CHECK(!history.AddClosingListener(follow));
    {
        TransactionScope scope(history, "Ordered");
    }
    CHECK(first.order == 1 && second.order == 2 && follow.order == 3);
    CHECK(!first.probeEdited && follow.probeEdited && follow.Touched(fixture.probe));

    // Write 구독자가 통지 중에 뺀 Follow 구독자는 이번에도 불리지 않는다.
    first.removeOther = &follow;
    {
        TransactionScope scope(history, "Removed");
    }
    CHECK(follow.calls == 1 && first.calls == 2 && second.calls == 2);
    history.RemoveClosingListener(first);
    history.RemoveClosingListener(second);
}

// 통지 안의 값 편집과 구조 기록이 닫히는 Transaction에 들고, undo가 함께 되돌리고 redo가 다시 한다.
TEST(TransactionClosing_RecordsIntoClosingTransaction) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    probe.edit = true;
    probe.addComponent = true;
    REQUIRE(history.AddClosingListener(probe));
    ClosingStepProbe steps;
    REQUIRE(history.AddListener(steps));
    uint64 id = 0;
    ObjectHandle spawned;
    {
        TransactionScope scope(history, "Edit Layer");
        id = scope.Id();
        auto made = SpawnActorRecorded<Actor>(history, *fixture.world);
        REQUIRE(made);
        spawned = made.Value();
        // 닫기 전에는 Spawn의 구조 기록 하나다.
        CHECK(steps.steps == 1);
    }

    // 통지 안 AddComponentRecorded도 구조 기록 통지를 낸다(18.7절).
    CHECK(steps.steps == 2);
    CHECK(probe.calls == 1);
    CHECK(probe.lastId == id);
    CHECK(probe.openInside);
    CHECK(probe.edited);
    REQUIRE(!probe.component.IsNull());
    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1);
    CHECK(fixture.Pointed() == fixture.target);
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed().IsNull());
    CHECK(!fixture.HasComponent(fixture.target, probe.component));
    auto state =
        fixture.world->With<Actor>(spawned, [](Actor& value) noexcept { return value.GetState(); });
    CHECK(!state || state.Value() == ActorState::PendingDestroy);
    REQUIRE(history.Redo());
    CHECK(fixture.Pointed() == fixture.target);
    CHECK(fixture.HasComponent(fixture.target, probe.component));
    history.RemoveListener(steps);
    history.RemoveClosingListener(probe);
}

// 아무것도 기록하지 않은 Transaction도 통지가 기록하면 확정된다. 통지가 기록하지 않으면 버린다.
TEST(TransactionClosing_EmptyTransactionKeepsListenerRecord) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    REQUIRE(history.AddClosingListener(probe));
    {
        TransactionScope scope(history, "Nothing");
    }

    CHECK(probe.calls == 1);
    CHECK(history.UndoCount() == 0);
    probe.edit = true;
    {
        TransactionScope scope(history, "Inspector Edit");
    }

    CHECK(probe.calls == 2);
    CHECK(probe.edited);
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed().IsNull());
    history.RemoveClosingListener(probe);
}

// 통지 안의 Begin은 중첩이고 그 End는 통지를 다시 부르지 않는다. 중첩 범위 안 편집도 같은
// Transaction에 든다. 같은 Transaction의 End·Cancel과 중첩 범위의 Cancel은 Busy다.
TEST(TransactionClosing_NestedAndReentry) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    probe.nest = true;
    probe.editInNest = true;
    probe.reenter = true;
    REQUIRE(history.AddClosingListener(probe));
    {
        TransactionScope scope(history, "Outer");
    }

    CHECK(probe.calls == 1);
    CHECK(probe.edited);
    CHECK(probe.nestedBegin == ErrorCode::None);
    CHECK(probe.nestedCancel == ErrorCode::Busy);
    CHECK(probe.nestedEnd == ErrorCode::None);
    CHECK(probe.endError == ErrorCode::Busy);
    CHECK(probe.cancelError == ErrorCode::Busy);
    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Pointed().IsNull());
    history.RemoveClosingListener(probe);
}

// Cancel, 깊이 2의 End, 안쪽이 취소한 Transaction을 바깥이 닫는 End는 부르지 않는다.
TEST(TransactionClosing_NotCalledForCancelAndInnerEnd) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    REQUIRE(history.AddClosingListener(probe));
    auto opened = history.Begin("Canceled");
    REQUIRE(opened);
    REQUIRE(fixture.EditPoint(fixture.target));
    REQUIRE(history.Cancel(opened.Value()));
    CHECK(probe.calls == 0);

    auto outer = history.Begin("Outer");
    REQUIRE(outer);
    auto inner = history.Begin("Inner");
    REQUIRE(inner);
    REQUIRE(history.End(inner.Value()));
    CHECK(probe.calls == 0);
    REQUIRE(history.Cancel(outer.Value()));
    // 바깥 범위의 늦은 End는 성공 무동작이다(취소된 id).
    REQUIRE(history.End(outer.Value()));
    CHECK(probe.calls == 0);

    // 안쪽이 깊이 2에서 바깥 전체를 취소하면 바깥 End는 성공 무동작이고 통지가 없다.
    auto second = history.Begin("Second Outer");
    REQUIRE(second);
    auto nested = history.Begin("Second Inner");
    REQUIRE(nested);
    REQUIRE(fixture.EditPoint(fixture.target));
    REQUIRE(history.Cancel(nested.Value()));
    CHECK(!history.IsOpen());
    REQUIRE(history.End(second.Value()));
    CHECK(probe.calls == 0);
    history.RemoveClosingListener(probe);
}

// 통지 중 제거는 즉시(앞 구독자가 뒤 구독자를 빼면 뒤는 불리지 않는다), 추가는 다음 닫기부터다.
// 남은 구독자는 등록 순으로 불린다.
TEST(TransactionClosing_RemoveAndAddDuringNotify) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    uint32 sequence = 0;
    ClosingProbe first(fixture);
    ClosingProbe middle(fixture);
    ClosingProbe last(fixture);
    ClosingProbe late(fixture);
    first.sequence = &sequence;
    middle.sequence = &sequence;
    last.sequence = &sequence;
    late.sequence = &sequence;
    first.removeOther = &middle;
    first.addOther = &late;
    REQUIRE(history.AddClosingListener(first));
    REQUIRE(history.AddClosingListener(middle));
    REQUIRE(history.AddClosingListener(last));
    CHECK(ClosingErrorOf(history.AddClosingListener(first)) == ErrorCode::InvalidArgument);
    {
        TransactionScope scope(history, "First");
    }

    CHECK(first.calls == 1);
    CHECK(middle.calls == 0);
    CHECK(last.calls == 1);
    CHECK(late.calls == 0);
    CHECK(first.order == 1);
    CHECK(last.order == 2);
    CHECK(first.addedOther == ErrorCode::None);

    first.removeOther = nullptr;
    first.addOther = nullptr;
    first.removeSelf = true;
    {
        TransactionScope scope(history, "Second");
    }

    // first(자기 제거) → last → late 순이다(빠진 middle 자리는 당겨졌다).
    CHECK(first.calls == 2);
    CHECK(middle.calls == 0);
    CHECK(last.calls == 2);
    CHECK(late.calls == 1);
    CHECK(first.order == 3);
    CHECK(last.order == 4);
    CHECK(late.order == 5);
    {
        TransactionScope scope(history, "Third");
    }

    CHECK(first.calls == 2);
    CHECK(last.calls == 3);
    CHECK(late.calls == 2);
    history.RemoveClosingListener(last);
    history.RemoveClosingListener(late);
}

// 열린 Interactive 편집이 있으면 통지 안의 구조 진입은 Busy다(통지는 그대로 불린다).
TEST(TransactionClosing_OpenInteractiveEditBlocksStructural) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    probe.addComponent = true;
    REQUIRE(history.AddClosingListener(probe));
    // 끌기는 숫자 필드다(참조 필드는 Interactive 편집 대상이 아니다).
    auto counter = fixture.world->AddComponent<CommandProbeComponent>(fixture.owner);
    REQUIRE(counter);
    auto lease = fixture.types.Acquire(TypeIdOf<CommandProbeComponent>());
    REQUIRE(lease);
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("count"), path));
    const ObjectHandle targets[] = {counter.Value()};
    const EditItem items[] = {{path.View(), EditChangeKind::Interactive}};
    auto opened = history.Begin("Drag");
    REQUIRE(opened);
    auto drag = InteractiveEdit::Begin(fixture.world->Objects(), fixture.world->Access(),
                                       EditRequest{targets, items, EditOrigin::User});
    REQUIRE(drag);
    REQUIRE(history.End(opened.Value()));
    CHECK(probe.calls == 1);
    CHECK(probe.component.IsNull());
    REQUIRE(drag.Value().Cancel());
    history.RemoveClosingListener(probe);
}

// 준비 구간 안의 End·Cancel은 Busy다(바깥 Spawn의 Transaction을 닫지 않는다).
TEST(TransactionClosing_PrepareSectionBlocksEndAndCancel) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    auto opened = history.Begin("Spawn");
    REQUIRE(opened);
    REQUIRE(history.BeginSpawnPrepare());
    CHECK(ClosingErrorOf(history.End(opened.Value())) == ErrorCode::Busy);
    CHECK(ClosingErrorOf(history.Cancel(opened.Value())) == ErrorCode::Busy);
    CHECK(history.EndSpawnPrepare().IsOk());
    CHECK(history.IsOpen());
    REQUIRE(history.End(opened.Value()));
}

// Limits는 만들 때 받은 값이다.
TEST(TransactionClosing_LimitsAreConstructionValues) {
    const TransactionLimits limits{.maxTransactions = ClosingMaxTransactions,
                                   .maxBoxes = ClosingMaxBoxes,
                                   .maxSnapshotBytes = ClosingMaxSnapshotBytes};
    ClosingFixture fixture(limits);
    REQUIRE(fixture.Start());
    const TransactionHistory& history = fixture.History();
    CHECK(history.Limits().maxTransactions == ClosingMaxTransactions);
    CHECK(history.Limits().maxBoxes == ClosingMaxBoxes);
    CHECK(history.Limits().maxSnapshotBytes == ClosingMaxSnapshotBytes);
}

} // namespace transaction_closing_tests_file

#endif
