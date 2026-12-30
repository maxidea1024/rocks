#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionBatch.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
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
#include <World/World.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 편집 문서·선택 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.3·18.4·18.7절
// ST4d1·ST4d2): 문서 revision이 내용 변경(값 편집·끌기 취소·undo·redo·구조 단계 기록·기록 없는 구조
// 진입)에서만 오르고 내용이 아닌 구조 단계(선택)에서는 오르지 않는다, 문서 표 번호, World 문서의
// 대상 판정, 선택 방식·순서·기록·합치기·통지·묶음·정리·Busy, 삭제 undo와 선택.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_document_tests_file {

using editor::AddComponentRecorded;
using editor::AnyRevision;
using editor::AttachRecorded;
using editor::DestroyActorsRecorded;
using editor::DestroyComponentsRecorded;
using editor::DetachRecorded;
using editor::DocumentId;
using editor::DocumentListener;
using editor::EditDocument;
using editor::EditDocuments;
using editor::FirstRevision;
using editor::SelectionBatch;
using editor::SelectionCause;
using editor::SelectionEvent;
using editor::SelectionListener;
using editor::SelectionMode;
using editor::SelectionSet;
using editor::SpawnActorRecorded;
using editor::StructuralStep;
using editor::TransactionEvent;
using editor::TransactionEventKind;
using editor::TransactionHistory;
using editor::TransactionListener;
using editor::TransactionScope;
using editor::WorldDocument;
using world_fixture::ReferenceProbeComponent;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

class DocActor final : public Actor {
    ROCKS_NATIVE_TYPE(DocActor, Actor, 0x5d07a2c94e1b38f6ull, 0x8c3f61e0b27d49a5ull)

public:
    explicit DocActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 편집 World 하나와 그 문서다(소멸: 문서 → World → 등록).
struct Fixture {
    explicit Fixture(StringView name = "WorldDocument", uint32 context = 1) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        auto token = RegisterNativeClass<DocActor>(types);
        registered = registered && token.IsOk();
        if (token) {
            actorToken = token.Value();
            hasToken = true;
        }

        WorldDesc desc;
        desc.name = name;
        desc.context = {0x57444f43ull, context};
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
        document.Reset();
        world.Reset();
        if (hasToken) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        return registered && world && document && world->Initialize().IsOk() &&
               document->Start().IsOk();
    }

    TransactionHistory& History() noexcept {
        return document->History();
    }

    // probe의 강한 참조를 기록되는 편집으로 바꾼다.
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

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken;
    bool hasToken = false;
    bool registered = false;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
};

// revision 통지 횟수와 마지막 값을 센다.
class RevisionProbe final : public DocumentListener {
public:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override {
        (void)document;
        ++count;
        last = revision;
    }

    usize count = 0;
    uint64 last = 0;
};

// 마지막 통지의 종류와 contentChanged를 받는다.
class ContentProbe final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::HistoryChanged) {
            return;
        }

        kind = event.kind;
        content = event.contentChanged;
    }

    TransactionEventKind kind = TransactionEventKind::HistoryChanged;
    bool content = true;
};

// 내용이 아닌 구조 단계다(선택 단계 흉내 — ChangesContent·TouchesObjects 거짓). 적용마다 쪽을
// 바꾸고 바꾼 수 1을 낸다.
class MarkerStep final : public StructuralStep {
public:
    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool toRedoSide) noexcept override {
        changed = redoSide != toRedoSide;
        redoSide = toRedoSide;
        return Result<void>::Success();
    }

    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override {
        (void)revived;
        (void)removed;
        return changed ? 1 : 0;
    }

    bool Covers(ObjectHandle handle) const noexcept override {
        (void)handle;
        return false;
    }

    bool ChangesContent() const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // World 객체 handle을 쥐지 않는다(15장 15.13절 4 — 명시적 무동작).
    Result<bool> RemapObjects(const editor::ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    bool redoSide = false;
    bool changed = false;
};

// 선택 통지를 센다. 받는 동안 다시 바꿔 보면(reenter) 그 결과를 남긴다.
class SelectionProbe final : public SelectionListener {
public:
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override {
        ++count;
        last = event;
        if (reenter != nullptr) {
            const ObjectHandle none[] = {ObjectHandle{}};
            auto nested = reenter->Apply({SelectionMode::Add, none});
            reentered = nested ? ErrorCode::None : nested.Error();
            reenter = nullptr;
        }

        (void)selection;
    }

    usize count = 0;
    SelectionEvent last{};
    SelectionSet* reenter = nullptr;
    ErrorCode reentered = ErrorCode::None;
};

// 편집 Before 안에서 선택을 바꿔 본다(열린 편집 — Busy).
class BeforeEditSelector final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        if (selection != nullptr) {
            auto changed = selection->Apply({SelectionMode::Clear, {}});
            result = changed ? ErrorCode::None : changed.Error();
            selection = nullptr;
        }
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
    }

    SelectionSet* selection = nullptr;
    ErrorCode result = ErrorCode::None;
};

// StepRecorded를 받는 동안 기록부를 바꿔 본다(진입점이 돌아가기 전 — 모두 Busy여야 한다).
class RecordedMutator final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind != TransactionEventKind::StepRecorded || history == nullptr) {
            return;
        }

        TransactionHistory& owner = *history;
        history = nullptr;
        auto canceled = owner.Cancel(event.id);
        cancel = canceled ? ErrorCode::None : canceled.Error();
        auto ended = owner.End(event.id);
        end = ended ? ErrorCode::None : ended.Error();
        auto begun = owner.Begin("Nested", {});
        begin = begun ? ErrorCode::None : begun.Error();
        auto spawned = SpawnActorRecorded<DocActor>(owner, *world);
        spawn = spawned ? ErrorCode::None : spawned.Error();
    }

    TransactionHistory* history = nullptr;
    World* world = nullptr;
    ErrorCode cancel = ErrorCode::None;
    ErrorCode end = ErrorCode::None;
    ErrorCode begin = ErrorCode::None;
    ErrorCode spawn = ErrorCode::None;
};

// revision 통지 안에서 구조 진입점을 불러 본다(undo 적용 중이면 Busy여야 한다).
class RevisionSpawner final : public DocumentListener {
public:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override {
        (void)document;
        (void)revision;
        if (history == nullptr) {
            return;
        }

        TransactionHistory& owner = *history;
        history = nullptr;
        auto spawned = SpawnActorRecorded<DocActor>(owner, *world);
        spawn = spawned ? ErrorCode::None : spawned.Error();
    }

    TransactionHistory* history = nullptr;
    World* world = nullptr;
    ErrorCode spawn = ErrorCode::None;
};

// revision 통지 안에서 자신과 다음 구독자를 뗀다.
class RevisionRemover final : public DocumentListener {
public:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override {
        (void)revision;
        ++count;
        EditDocument& owner = const_cast<EditDocument&>(document);
        owner.RemoveListener(*this);
        if (next != nullptr) {
            owner.RemoveListener(*next);
        }
    }

    usize count = 0;
    DocumentListener* next = nullptr;
};

bool SelectionIs(const SelectionSet& selection,
                 std::initializer_list<ObjectHandle> expected) noexcept {
    const Span<const ObjectHandle> elements = selection.Elements();
    if (elements.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const ObjectHandle handle : expected) {
        if (!(elements[index++] == handle) || !selection.Contains(handle)) {
            return false;
        }
    }

    return true;
}

} // namespace

// revision은 내용 변경마다 오른다: 기록 없는 구조 진입, 열린 Transaction 안 구조 기록(End 전에),
// 값 편집, undo·redo. 같은 값 편집은 오르지 않는다. 구독자가 오를 때마다 새 값을 받는다.
TEST(WorldDocument_RevisionTracksContent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    RevisionProbe probe;
    REQUIRE(document.AddListener(probe));
    CHECK(document.AddListener(probe).Error() == ErrorCode::InvalidArgument);
    CHECK(document.Revision() == FirstRevision);

    // 열린 Transaction 없이 Spawn — 기록은 없어도 오른다(Unrecorded).
    uint64 seen = document.Revision();
    auto loose = SpawnActorRecorded<DocActor>(history, world);
    REQUIRE(loose);
    CHECK(history.UndoCount() == 0);
    CHECK(document.Revision() > seen);
    CHECK(probe.last == document.Revision());

    // 열린 Transaction 안의 Spawn은 End 전에 오른다(StepRecorded).
    ObjectHandle actor{};
    {
        TransactionScope scope(history, "Add Actor");
        seen = document.Revision();
        auto spawned = SpawnActorRecorded<DocActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
        CHECK(document.Revision() > seen);
    }

    auto probeComponent = world.AddComponent<ReferenceProbeComponent>(actor);
    REQUIRE(probeComponent);
    const ObjectHandle component = probeComponent.Value();

    // 값 편집은 오르고, 같은 값 편집은 오르지 않는다.
    seen = document.Revision();
    {
        TransactionScope scope(history, "Point");
        REQUIRE(fixture.EditPoint(component, actor));
    }

    CHECK(document.Revision() > seen);
    seen = document.Revision();
    const usize notified = probe.count;
    {
        TransactionScope scope(history, "Same");
        REQUIRE(!fixture.EditPoint(component, actor));
    }

    CHECK(document.Revision() == seen);
    CHECK(probe.count == notified);

    // undo·redo는 오른다(값 단계·구조 단계 모두).
    for (uint32 round = 0; round < 2; ++round) {
        seen = document.Revision();
        REQUIRE(history.Undo());
        CHECK(document.Revision() > seen);
        seen = document.Revision();
        REQUIRE(history.Redo());
        CHECK(document.Revision() > seen);
    }

    document.RemoveListener(probe);
    seen = probe.count;
    REQUIRE(history.Undo());
    CHECK(probe.count == seen);
}

// 내용이 아닌 구조 단계(선택)는 기록·undo·redo·Cancel 모두 revision을 올리지 않고 통지의
// contentChanged도 거짓이다. 단계를 바꿨으면 쓴 것으로 센다(적용 결과 structuralApplied).
TEST(WorldDocument_NonContentStepKeepsRevision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    ContentProbe events;
    REQUIRE(history.AddListener(events));
    const uint64 start = document.Revision();
    {
        TransactionScope scope(history, "Select");
        auto made = UniquePtr<MarkerStep>::TryMake(fixture.allocator);
        REQUIRE(made);
        MarkerStep* marker = made.Value().Get();
        UniquePtr<StructuralStep> step = Move(made.Value());
        REQUIRE(history.RecordStructural(step));
        CHECK(history.LastOpenStep() == marker);
    }

    CHECK(history.LastOpenStep() == nullptr);
    CHECK(history.UndoCount() == 1);
    CHECK(document.Revision() == start);
    CHECK(events.kind == TransactionEventKind::Finalized && !events.content);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1);
    CHECK(events.kind == TransactionEventKind::UndoApplied && !events.content);
    REQUIRE(history.Redo());
    CHECK(events.kind == TransactionEventKind::RedoApplied && !events.content);
    CHECK(document.Revision() == start);

    // 열린 Transaction의 마지막 단계가 값 단계면 LastOpenStep은 null이다.
    auto spawned = fixture.world->SpawnActor<DocActor>();
    REQUIRE(spawned);
    auto added = fixture.world->AddComponent<ReferenceProbeComponent>(spawned.Value());
    REQUIRE(added);
    {
        TransactionScope scope(history, "Mixed");
        auto made = UniquePtr<MarkerStep>::TryMake(fixture.allocator);
        REQUIRE(made);
        UniquePtr<StructuralStep> step = Move(made.Value());
        REQUIRE(history.RecordStructural(step));
        REQUIRE(fixture.EditPoint(added.Value(), spawned.Value()));
        CHECK(history.LastOpenStep() == nullptr);
    }

    history.RemoveListener(events);
}

// 문서 표는 1부터 번호를 주고 다시 쓰지 않는다. 같은 문서를 두 번 등록할 수 없고, 뗀 문서는 번호가
// 없다. World 문서의 대상은 그 World의 살아 있는 Actor·Component다(파괴 대기·다른 World·null 아님).
TEST(WorldDocument_RegistryAndContains) {
    Fixture first("FirstDocument", 1);
    Fixture second("SecondDocument", 2);
    REQUIRE(first.Start());
    REQUIRE(second.Start());
    EditDocuments documents(first.allocator);
    auto a = documents.Register(*first.document);
    REQUIRE(a);
    auto b = documents.Register(*second.document);
    REQUIRE(b);
    CHECK(a.Value().value == 1 && b.Value().value == 2);
    CHECK(first.document->Id() == a.Value());
    CHECK(documents.Register(*first.document).Error() == ErrorCode::InvalidArgument);
    CHECK(documents.Find(b.Value()) == second.document.Get());
    CHECK(documents.Find(DocumentId{}) == nullptr);
    documents.Unregister(*second.document);
    CHECK(!second.document->Id().IsValid());
    CHECK(documents.Find(b.Value()) == nullptr);
    auto c = documents.Register(*second.document);
    REQUIRE(c);
    CHECK(c.Value().value == 3);

    World& world = *first.world;
    auto actor = world.SpawnActor<DocActor>();
    REQUIRE(actor);
    auto component = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(component);
    auto other = second.world->SpawnActor<DocActor>();
    REQUIRE(other);
    CHECK(first.document->Contains(actor.Value()));
    CHECK(first.document->Contains(component.Value()));
    CHECK(!first.document->Contains(other.Value()));
    CHECK(!first.document->Contains(ObjectHandle{}));
    CHECK(first.document->TargetScope(actor.Value()) == EditScope::Instance);
    REQUIRE(world.DestroyComponent(component.Value()));
    CHECK(!first.document->Contains(component.Value()));
    REQUIRE(world.DestroyActor(actor.Value()));
    CHECK(!first.document->Contains(actor.Value()));
    CHECK(!first.document->IsReadOnly() && !first.document->AcceptsRemote());
    CHECK(AnyRevision == 0);
    documents.Unregister(*first.document);
    documents.Unregister(*second.document);
}

// 선택 방식 다섯과 순서: Replace(중복 제거·순서)·Add(있는 것은 자리 유지)·Remove·Toggle(빼고 끝에
// 붙임)·Clear. 살아 있지 않은 handle은 넣지 않고 센다. 같은 결과면 통지가 없다. Transaction 밖이면
// 기록하지 않는다. 선택은 revision을 올리지 않는다.
TEST(Selection_ModesAndOrder) {
    Fixture fixture;
    Fixture other("OtherSelection", 2);
    REQUIRE(fixture.Start());
    REQUIRE(other.Start());
    World& world = *fixture.world;
    SelectionSet& selection = fixture.document->Selection();
    SelectionProbe probe;
    REQUIRE(selection.AddListener(probe));
    auto a = world.SpawnActor<DocActor>();
    auto b = world.SpawnActor<DocActor>();
    auto c = world.SpawnActor<DocActor>();
    auto foreign = other.world->SpawnActor<DocActor>();
    REQUIRE(a && b && c && foreign);
    const uint64 revision = fixture.document->Revision();

    const ObjectHandle replace[] = {a.Value(), a.Value(), b.Value()};
    auto replaced = selection.Apply({SelectionMode::Replace, replace});
    REQUIRE(replaced);
    CHECK(replaced.Value().added == 2 && replaced.Value().removed == 0);
    CHECK(SelectionIs(selection, {a.Value(), b.Value()}));
    CHECK(probe.count == 1 && probe.last.cause == SelectionCause::Command);
    CHECK(probe.last.serial == selection.Serial());

    const ObjectHandle add[] = {c.Value(), a.Value(), ObjectHandle{}, foreign.Value()};
    auto added = selection.Apply({SelectionMode::Add, add});
    REQUIRE(added);
    CHECK(added.Value().added == 1 && added.Value().skipped == 2);
    CHECK(SelectionIs(selection, {a.Value(), b.Value(), c.Value()}));

    const ObjectHandle remove[] = {b.Value()};
    auto removed = selection.Apply({SelectionMode::Remove, remove});
    REQUIRE(removed);
    CHECK(removed.Value().removed == 1);
    CHECK(SelectionIs(selection, {a.Value(), c.Value()}));

    const ObjectHandle toggle[] = {a.Value(), b.Value()};
    auto toggled = selection.Apply({SelectionMode::Toggle, toggle});
    REQUIRE(toggled);
    CHECK(toggled.Value().added == 1 && toggled.Value().removed == 1);
    CHECK(SelectionIs(selection, {c.Value(), b.Value()}));

    // 같은 순서의 Replace는 바뀐 것이 없다 — 통지 없음. 순서만 바뀌면 바뀐 것이다.
    const usize notified = probe.count;
    const uint64 serial = selection.Serial();
    const ObjectHandle same[] = {c.Value(), b.Value()};
    REQUIRE(selection.Apply({SelectionMode::Replace, same}));
    CHECK(probe.count == notified && selection.Serial() == serial);
    const ObjectHandle swapped[] = {b.Value(), c.Value()};
    auto reordered = selection.Apply({SelectionMode::Replace, swapped});
    REQUIRE(reordered);
    CHECK(reordered.Value().added == 0 && reordered.Value().removed == 0);
    CHECK(SelectionIs(selection, {b.Value(), c.Value()}));
    CHECK(probe.count == notified + 1);

    auto cleared = selection.Apply({SelectionMode::Clear, {}});
    REQUIRE(cleared);
    CHECK(cleared.Value().removed == 2 && selection.Count() == 0);
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(fixture.document->Revision() == revision);
    selection.RemoveListener(probe);
}

// 열린 Transaction 안의 변경은 선택 단계 하나로 합쳐지고, undo·redo가 앞·뒤 목록을 순서까지
// 되돌린다(통지 cause Undo·Redo). 값 단계가 끼면 새 선택 단계다. 선택만 담은 Transaction은
// revision을 올리지 않는다.
TEST(Selection_RecordsInOpenTransaction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    auto b = world.SpawnActor<DocActor>();
    REQUIRE(a && b);
    const ObjectHandle first[] = {b.Value()};
    REQUIRE(selection.Apply({SelectionMode::Replace, first}));
    const uint64 revision = fixture.document->Revision();
    SelectionProbe probe;
    REQUIRE(selection.AddListener(probe));
    {
        TransactionScope scope(history, "Select");
        const ObjectHandle pick[] = {a.Value()};
        REQUIRE(selection.Apply({SelectionMode::Replace, pick}));
        const ObjectHandle more[] = {b.Value()};
        REQUIRE(selection.Apply({SelectionMode::Add, more}));
    }

    CHECK(history.UndoCount() == 1);
    CHECK(SelectionIs(selection, {a.Value(), b.Value()}));
    CHECK(fixture.document->Revision() == revision);
    REQUIRE(history.Undo());
    CHECK(SelectionIs(selection, {b.Value()}));
    CHECK(probe.last.cause == SelectionCause::Undo);
    REQUIRE(history.Redo());
    CHECK(SelectionIs(selection, {a.Value(), b.Value()}));
    CHECK(probe.last.cause == SelectionCause::Redo);
    CHECK(probe.count == 4);
    CHECK(fixture.document->Revision() == revision);

    // 값 단계가 끼면 선택 단계가 둘이다 — undo가 둘 다 되돌린다.
    auto added = world.AddComponent<ReferenceProbeComponent>(a.Value());
    REQUIRE(added);
    {
        TransactionScope scope(history, "Mixed");
        const ObjectHandle only[] = {a.Value()};
        REQUIRE(selection.Apply({SelectionMode::Replace, only}));
        REQUIRE(fixture.EditPoint(added.Value(), b.Value()));
        REQUIRE(selection.Apply({SelectionMode::Clear, {}}));
    }

    CHECK(selection.Count() == 0);
    REQUIRE(history.Undo());
    CHECK(SelectionIs(selection, {a.Value(), b.Value()}));
    selection.RemoveListener(probe);
}

// 묶음은 범위 끝에 한 번 알린다(겹치면 바깥 끝). Prune은 기록 없이 사라진 객체를 빼고 cause
// Prune으로 알린다. Apply도 먼저 정리한다.
TEST(Selection_BatchAndPrune) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    auto b = world.SpawnActor<DocActor>();
    auto c = world.SpawnActor<DocActor>();
    REQUIRE(a && b && c);
    SelectionProbe probe;
    REQUIRE(selection.AddListener(probe));
    {
        SelectionBatch outer(selection);
        {
            SelectionBatch inner(selection);
            const ObjectHandle pick[] = {a.Value(), b.Value()};
            REQUIRE(selection.Apply({SelectionMode::Replace, pick}));
        }

        const ObjectHandle more[] = {c.Value()};
        REQUIRE(selection.Apply({SelectionMode::Add, more}));
        CHECK(probe.count == 0);
    }

    CHECK(probe.count == 1 && probe.last.serial == selection.Serial());
    CHECK(SelectionIs(selection, {a.Value(), b.Value(), c.Value()}));

    REQUIRE(world.DestroyActor(b.Value()));
    CHECK(selection.Prune() == 1);
    CHECK(probe.last.cause == SelectionCause::Prune);
    CHECK(SelectionIs(selection, {a.Value(), c.Value()}));
    CHECK(selection.Prune() == 0);

    REQUIRE(world.DestroyActor(a.Value()));
    const ObjectHandle again[] = {c.Value()};
    REQUIRE(selection.Apply({SelectionMode::Add, again}));
    CHECK(SelectionIs(selection, {c.Value()}));
    CHECK(probe.last.cause == SelectionCause::Prune);
    selection.RemoveListener(probe);
}

// 기록할 수 없는 상태에서는 바꾸지 않고 Busy다: 열린 편집(관찰자 Before 안), 기록부 적용 중(undo
// 통지 안). 선택은 그대로다.
TEST(Selection_BusyStates) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    REQUIRE(a);
    auto added = world.AddComponent<ReferenceProbeComponent>(a.Value());
    REQUIRE(added);
    const ObjectHandle pick[] = {a.Value()};
    REQUIRE(selection.Apply({SelectionMode::Replace, pick}));

    BeforeEditSelector selector;
    selector.selection = &selection;
    REQUIRE(fixture.document->Editing().Observers().Add(selector));
    {
        TransactionScope scope(history, "Point");
        REQUIRE(fixture.EditPoint(added.Value(), a.Value()));
    }

    fixture.document->Editing().Observers().Remove(selector);
    CHECK(selector.result == ErrorCode::Busy);
    CHECK(SelectionIs(selection, {a.Value()}));

    {
        TransactionScope scope(history, "Clear");
        REQUIRE(selection.Apply({SelectionMode::Clear, {}}));
    }

    SelectionProbe probe;
    probe.reenter = &selection;
    REQUIRE(selection.AddListener(probe));
    REQUIRE(history.Undo());
    CHECK(probe.reentered == ErrorCode::Busy);
    CHECK(SelectionIs(selection, {a.Value()}));
    selection.RemoveListener(probe);
}

// 선택을 빼고 지운 Transaction을 undo하면 같은 handle로 되살아나 선택도 같은 순서로 돌아온다(구조
// 단계를 먼저 되돌린 뒤 선택 단계). redo는 다시 빼고 지운다.
TEST(Selection_DeleteUndoRestoresSelection) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    auto b = world.SpawnActor<DocActor>();
    auto c = world.SpawnActor<DocActor>();
    REQUIRE(a && b && c);
    const ObjectHandle pick[] = {a.Value(), b.Value(), c.Value()};
    REQUIRE(selection.Apply({SelectionMode::Replace, pick}));
    {
        TransactionScope scope(history, "Delete");
        const ObjectHandle doomed[] = {a.Value(), b.Value()};
        REQUIRE(selection.Apply({SelectionMode::Remove, doomed}));
        REQUIRE(DestroyActorsRecorded(history, world, doomed));
    }

    CHECK(SelectionIs(selection, {c.Value()}));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(fixture.document->Contains(a.Value()) && fixture.document->Contains(b.Value()));
        CHECK(SelectionIs(selection, {a.Value(), b.Value(), c.Value()}));
        REQUIRE(history.Redo());
        CHECK(!fixture.document->Contains(a.Value()));
        CHECK(SelectionIs(selection, {c.Value()}));
    }
}

// Cancel은 내용 단계를 되돌렸을 때만 contentChanged가 참이고 revision이 오른다(구조 단계 기록과
// Cancel 모두). 내용이 아닌 단계만 담은 Cancel·확정 기록 없는 End는 거짓이다. 값 단계와 내용이 아닌
// 단계가 섞인 Transaction의 undo는 통지가 거짓이어도(값 쓰기는 문서가 OnUndoApplied로 센다)
// revision이 한 번 오른다.
TEST(WorldDocument_CancelAndEmptyEnd) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    ContentProbe events;
    REQUIRE(history.AddListener(events));
    RevisionProbe probe;
    REQUIRE(document.AddListener(probe));

    // 내용이 아닌 단계만 담은 Cancel.
    uint64 seen = document.Revision();
    {
        TransactionScope scope(history, "Select");
        auto made = UniquePtr<MarkerStep>::TryMake(fixture.allocator);
        REQUIRE(made);
        UniquePtr<StructuralStep> step = Move(made.Value());
        REQUIRE(history.RecordStructural(step));
        REQUIRE(scope.Cancel());
    }

    CHECK(events.kind == TransactionEventKind::Canceled && !events.content);
    CHECK(document.Revision() == seen);

    // 구조 생성 Cancel — 기록 때 한 번, Cancel 때 한 번 오른다.
    ObjectHandle actor{};
    {
        TransactionScope scope(history, "Spawn");
        auto spawned = SpawnActorRecorded<DocActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
        CHECK(document.Revision() == seen + 1);
        REQUIRE(scope.Cancel());
    }

    CHECK(events.kind == TransactionEventKind::Canceled && events.content);
    CHECK(document.Revision() == seen + 2);
    CHECK(!document.Contains(actor));
    CHECK(history.UndoCount() == 0);

    // 확정 기록 없는 End.
    seen = document.Revision();
    {
        TransactionScope scope(history, "Nothing");
    }

    CHECK(events.kind == TransactionEventKind::Canceled && !events.content);
    CHECK(document.Revision() == seen);

    // 값 단계 + 내용이 아닌 단계 undo.
    auto target = world.SpawnActor<DocActor>();
    REQUIRE(target);
    auto added = world.AddComponent<ReferenceProbeComponent>(target.Value());
    REQUIRE(added);
    {
        TransactionScope scope(history, "Mixed");
        REQUIRE(fixture.EditPoint(added.Value(), target.Value()));
        auto made = UniquePtr<MarkerStep>::TryMake(fixture.allocator);
        REQUIRE(made);
        UniquePtr<StructuralStep> step = Move(made.Value());
        REQUIRE(history.RecordStructural(step));
    }

    seen = document.Revision();
    const usize notified = probe.count;
    REQUIRE(history.Undo());
    CHECK(events.kind == TransactionEventKind::UndoApplied && !events.content);
    CHECK(document.Revision() == seen + 1);
    CHECK(probe.count == notified + 1);
    document.RemoveListener(probe);
    history.RemoveListener(events);
}

// 열린 Transaction 없는 구조 진입점은 모두 revision을 올린다(Unrecorded — AddComponent·Attach·
// Detach·Component 삭제·Actor 삭제). 이미 그 상태인 Attach·부모 없는 Detach는 올리지 않는다.
TEST(WorldDocument_UnrecordedEntryPoints) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    auto actor = world.SpawnActor<DocActor>();
    REQUIRE(actor);
    auto parent = world.AddComponent<SceneComponent>(actor.Value());
    REQUIRE(parent);
    // 루트가 있어야 더한 child가 루트가 되지 않아 지울 수 있다(17.11절 c3 개정 20).
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(parent.Value());
    }));

    uint64 seen = document.Revision();
    auto child = AddComponentRecorded<SceneComponent>(history, world, actor.Value());
    REQUIRE(child);
    CHECK(document.Revision() == seen + 1);

    seen = document.Revision();
    REQUIRE(AttachRecorded(history, world, child.Value(), parent.Value()));
    CHECK(document.Revision() == seen + 1);
    seen = document.Revision();
    REQUIRE(AttachRecorded(history, world, child.Value(), parent.Value()));
    CHECK(document.Revision() == seen);

    REQUIRE(DetachRecorded(history, world, child.Value()));
    CHECK(document.Revision() == seen + 1);
    seen = document.Revision();
    REQUIRE(DetachRecorded(history, world, child.Value()));
    CHECK(document.Revision() == seen);

    const ObjectHandle components[] = {child.Value()};
    REQUIRE(DestroyComponentsRecorded(history, world, components));
    CHECK(document.Revision() == seen + 1);

    seen = document.Revision();
    const ObjectHandle actors[] = {actor.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, actors));
    CHECK(document.Revision() == seen + 1);
    CHECK(history.UndoCount() == 0);
}

// StepRecorded 통지 동안 Begin·End·Cancel·구조 진입은 Busy다(구독자가 방금 기록한 변경을 되돌리지
// 못한다 — 진입점의 성공이 참이다). undo 적용 도중 부른 구조 진입점은 열린 Transaction이 없어도
// Busy다(기록 없이 World를 바꾸지 않는다).
TEST(WorldDocument_EntryBusyWhileNotifyingOrApplying) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    RecordedMutator mutator;
    mutator.history = &history;
    mutator.world = &world;
    REQUIRE(history.AddListener(mutator));
    ObjectHandle actor{};
    {
        TransactionScope scope(history, "Spawn");
        auto spawned = SpawnActorRecorded<DocActor>(history, world);
        REQUIRE(spawned);
        actor = spawned.Value();
    }

    CHECK(mutator.history == nullptr);
    CHECK(mutator.cancel == ErrorCode::Busy);
    CHECK(mutator.end == ErrorCode::Busy);
    CHECK(mutator.begin == ErrorCode::Busy);
    CHECK(mutator.spawn == ErrorCode::Busy);
    CHECK(document.Contains(actor));
    CHECK(history.UndoCount() == 1);
    history.RemoveListener(mutator);

    // 값 undo 적용 중(OnUndoApplied → revision 통지) 구조 진입.
    auto added = world.AddComponent<ReferenceProbeComponent>(actor);
    REQUIRE(added);
    {
        TransactionScope scope(history, "Point");
        REQUIRE(fixture.EditPoint(added.Value(), actor));
    }

    RevisionSpawner spawner;
    spawner.history = &history;
    spawner.world = &world;
    REQUIRE(document.AddListener(spawner));
    REQUIRE(history.Undo());
    CHECK(spawner.history == nullptr);
    CHECK(spawner.spawn == ErrorCode::Busy);
    document.RemoveListener(spawner);
}

// revision 통지 안에서 구독자를 떼면 이번 발행에서 뗀 뒤 구독자는 받지 않고 다음 발행부터 빠진다.
TEST(WorldDocument_ListenerRemovedDuringNotify) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    WorldDocument& document = *fixture.document;
    TransactionHistory& history = fixture.History();
    RevisionRemover remover;
    RevisionProbe after;
    remover.next = &after;
    REQUIRE(document.AddListener(remover));
    REQUIRE(document.AddListener(after));
    REQUIRE(SpawnActorRecorded<DocActor>(history, *fixture.world));
    CHECK(remover.count == 1);
    CHECK(after.count == 0);
    REQUIRE(SpawnActorRecorded<DocActor>(history, *fixture.world));
    CHECK(remover.count == 1);
    CHECK(after.count == 0);
    REQUIRE(document.AddListener(after));
    REQUIRE(SpawnActorRecorded<DocActor>(history, *fixture.world));
    CHECK(after.count == 1);
    document.RemoveListener(after);
}

// Cancel은 합친 선택 단계를 앞 목록으로 되돌리고 cause Undo로 한 번 알린다. 합친 뒤 앞·뒤 목록이
// 같아지면 선택은 그대로이고 기록은 남되 적용해도 통지가 없다. redo의 뒤 목록에 살아 있지 않은
// handle이 있으면 건너뛴다.
TEST(Selection_CancelAndMergedNoop) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    auto b = world.SpawnActor<DocActor>();
    REQUIRE(a && b);
    const ObjectHandle pickA[] = {a.Value()};
    const ObjectHandle pickB[] = {b.Value()};
    REQUIRE(selection.Apply({SelectionMode::Replace, pickA}));
    SelectionProbe probe;
    REQUIRE(selection.AddListener(probe));

    // 합친 단계의 Cancel.
    {
        TransactionScope scope(history, "Select");
        REQUIRE(selection.Apply({SelectionMode::Replace, pickB}));
        REQUIRE(selection.Apply({SelectionMode::Add, pickA}));
        CHECK(SelectionIs(selection, {b.Value(), a.Value()}));
        const usize before = probe.count;
        REQUIRE(scope.Cancel());
        CHECK(probe.count == before + 1);
        CHECK(probe.last.cause == SelectionCause::Undo);
    }

    CHECK(SelectionIs(selection, {a.Value()}));
    CHECK(history.UndoCount() == 0);

    // 합친 뒤 같아진 단계.
    {
        TransactionScope scope(history, "Select Back");
        REQUIRE(selection.Apply({SelectionMode::Replace, pickB}));
        REQUIRE(selection.Apply({SelectionMode::Replace, pickA}));
    }

    CHECK(SelectionIs(selection, {a.Value()}));
    CHECK(history.UndoCount() == 1);
    usize notified = probe.count;
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(probe.count == notified);
    REQUIRE(history.Redo());
    CHECK(probe.count == notified);

    // redo의 뒤 목록에 사라진 handle.
    {
        TransactionScope scope(history, "Select B");
        REQUIRE(selection.Apply({SelectionMode::Replace, pickB}));
    }

    REQUIRE(history.Undo());
    CHECK(SelectionIs(selection, {a.Value()}));
    REQUIRE(world.DestroyActor(b.Value()));
    REQUIRE(history.Redo());
    CHECK(selection.Count() == 0);
    selection.RemoveListener(probe);
}

// 살아 있지 않은 handle은 넣는 경우만 skipped로 센다(Remove·Toggle의 빼는 쪽은 세지 않는다).
// 진입점을 직접 불러 지운 객체(기록 없는 삭제)와 undo가 없앤 객체는 cause Prune으로 선택에서
// 빠진다.
TEST(Selection_SkippedAndPruneFromHistory) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    World& world = *fixture.world;
    TransactionHistory& history = fixture.History();
    SelectionSet& selection = fixture.document->Selection();
    auto a = world.SpawnActor<DocActor>();
    auto dead = world.SpawnActor<DocActor>();
    REQUIRE(a && dead);
    REQUIRE(world.DestroyActor(dead.Value()));
    const ObjectHandle withDead[] = {a.Value(), dead.Value()};
    auto added = selection.Apply({SelectionMode::Add, withDead});
    REQUIRE(added);
    CHECK(added.Value().added == 1 && added.Value().skipped == 1);
    const ObjectHandle onlyDead[] = {dead.Value()};
    auto removed = selection.Apply({SelectionMode::Remove, onlyDead});
    REQUIRE(removed);
    CHECK(removed.Value().removed == 0 && removed.Value().skipped == 0);
    auto toggled = selection.Apply({SelectionMode::Toggle, onlyDead});
    REQUIRE(toggled);
    CHECK(toggled.Value().added == 0 && toggled.Value().skipped == 1);
    CHECK(SelectionIs(selection, {a.Value()}));

    // 기록 없는 삭제(Unrecorded).
    SelectionProbe probe;
    REQUIRE(selection.AddListener(probe));
    const ObjectHandle actors[] = {a.Value()};
    REQUIRE(DestroyActorsRecorded(history, world, actors));
    CHECK(selection.Count() == 0);
    CHECK(probe.count == 1 && probe.last.cause == SelectionCause::Prune);

    // undo가 없앤 생성.
    ObjectHandle spawned{};
    {
        TransactionScope scope(history, "Spawn");
        auto made = SpawnActorRecorded<DocActor>(history, world);
        REQUIRE(made);
        spawned = made.Value();
    }

    const ObjectHandle pickSpawned[] = {spawned};
    REQUIRE(selection.Apply({SelectionMode::Replace, pickSpawned}));
    const usize before = probe.count;
    REQUIRE(history.Undo());
    CHECK(selection.Count() == 0);
    CHECK(probe.count == before + 1 && probe.last.cause == SelectionCause::Prune);
    selection.RemoveListener(probe);
}

} // namespace world_document_tests_file

#endif
