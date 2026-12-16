#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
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
#include <World/World.h>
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
using editor::RegistryEditing;
using editor::SpawnActorRecorded;
using editor::TransactionClosingListener;
using editor::TransactionHistory;
using editor::TransactionLimits;
using editor::TransactionScope;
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

    // probe의 strong 참조를 기록되는 편집으로 value로 바꾼다.
    bool EditPoint(ObjectHandle value) noexcept {
        auto lease = types.Acquire(TypeIdOf<ReferenceProbeComponent>());
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("strong"), path)) {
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
        openInside = history.IsOpen() && history.OpenId() == id;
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

        if (addOther != nullptr) {
            addedOther = ClosingErrorOf(history.AddClosingListener(*addOther));
        }
    }

    ClosingFixture& fixture;
    uint32 calls = 0;
    uint64 lastId = 0;
    bool openInside = false;
    bool edit = false;
    bool edited = false;
    bool addComponent = false;
    ObjectHandle component{};
    bool nest = false;
    ErrorCode nestedBegin = ErrorCode::None;
    ErrorCode nestedEnd = ErrorCode::None;
    bool reenter = false;
    ErrorCode endError = ErrorCode::None;
    ErrorCode cancelError = ErrorCode::None;
    bool removeSelf = false;
    ClosingProbe* addOther = nullptr;
    ErrorCode addedOther = ErrorCode::None;
};

} // namespace

// 통지 안의 값 편집과 구조 기록이 닫히는 Transaction에 들고, undo가 함께 되돌리고 redo가 다시 한다.
TEST(TransactionClosing_RecordsIntoClosingTransaction) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    probe.edit = true;
    probe.addComponent = true;
    REQUIRE(history.AddClosingListener(probe));
    uint64 id = 0;
    {
        TransactionScope scope(history, "Edit Layer");
        id = scope.Id();
        REQUIRE(SpawnActorRecorded<Actor>(history, *fixture.world));
    }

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
    REQUIRE(history.Redo());
    CHECK(fixture.Pointed() == fixture.target);
    CHECK(fixture.HasComponent(fixture.target, probe.component));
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

// 통지 안의 Begin은 중첩이고 그 End는 통지를 다시 부르지 않는다. 같은 Transaction의 End·Cancel은
// Busy다.
TEST(TransactionClosing_NestedAndReentry) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe probe(fixture);
    probe.edit = true;
    probe.nest = true;
    probe.reenter = true;
    REQUIRE(history.AddClosingListener(probe));
    {
        TransactionScope scope(history, "Outer");
    }

    CHECK(probe.calls == 1);
    CHECK(probe.nestedBegin == ErrorCode::None);
    CHECK(probe.nestedEnd == ErrorCode::None);
    CHECK(probe.endError == ErrorCode::Busy);
    CHECK(probe.cancelError == ErrorCode::Busy);
    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1);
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
    history.RemoveClosingListener(probe);
}

// 통지 중 제거는 즉시(같은 통지의 뒤 구독자도 그 뒤로 받지 않는다), 추가는 다음 닫기부터다.
TEST(TransactionClosing_RemoveAndAddDuringNotify) {
    ClosingFixture fixture;
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ClosingProbe first(fixture);
    ClosingProbe late(fixture);
    first.removeSelf = true;
    first.addOther = &late;
    REQUIRE(history.AddClosingListener(first));
    CHECK(ClosingErrorOf(history.AddClosingListener(first)) == ErrorCode::InvalidArgument);
    {
        TransactionScope scope(history, "First");
    }

    CHECK(first.calls == 1);
    CHECK(first.addedOther == ErrorCode::None);
    CHECK(late.calls == 0);
    {
        TransactionScope scope(history, "Second");
    }

    CHECK(first.calls == 1);
    CHECK(late.calls == 1);
    history.RemoveClosingListener(late);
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
