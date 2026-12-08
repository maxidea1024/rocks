#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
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

// 편집 문서 시험이다(Docs/Design/RocksStrata/18-SelectionAndCommands.ko.md 18.3·18.7절 ST4d1):
// 문서 revision이 내용 변경(값 편집·끌기 취소·undo·redo·구조 단계 기록·기록 없는 구조 진입)에서만
// 오르고 내용이 아닌 구조 단계(선택)에서는 오르지 않는다, 문서 표 번호, World 문서의 대상 판정.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace world_document_tests_file {

using editor::AnyRevision;
using editor::DocumentId;
using editor::DocumentListener;
using editor::EditDocument;
using editor::EditDocuments;
using editor::FirstRevision;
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

    usize BoxCount() const noexcept override {
        return 1;
    }

    bool redoSide = false;
    bool changed = false;
};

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

} // namespace world_document_tests_file

#endif
