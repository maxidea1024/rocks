#include <ReflectionTestFixtures/EditFixture.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 기록부 reload remap 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 3·4, 18장
// 18.4절 — RM1b): 값 기록 대상 교체와 undo·redo가 새 객체에 쓰임, 참조 기록 교체·옛 대상 고정
// 풀림(회수), ended 대상·참조(대상 빼기·null·빈 Transaction 빼기와 장벽 보정), 새 revision 다시
// 묶기와 지운 필드·기대 타입이 바뀐 참조 필드 버리기, revisedTypes만 있는 제자리 다시 묶기, 지금
// 없는 대상은 묶지 않음, 관계없는 reload는 통지 없음, 입력 오류(아무것도 바뀌지 않음), 구조 단계
// Destroyed·다른 실패면 구간 끝 비우기와 예약 뒤 두 번째 Remap, 장벽 아래 Transaction을 뺄 때 장벽
// 보정, 선택 집합 Remap(Reinstanced 통지·이미 있는 새 handle)과 선택 단계 교체·ended 빼기.
namespace transaction_remap_tests_file {

using namespace rocks;
using namespace rocks::editor;
using EditTarget = reflection_fixture::EditTarget;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Guid EditTargetFieldId(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<EditTarget>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x524D4150, 1}),
          editing(allocator_, registry, registry.OwnerAccess(), {}) {
    }

    bool Start() noexcept {
        auto token = GeneratedType<EditTarget>::Register(types);
        if (!token) {
            return false;
        }

        targetToken = token.Value();
        auto lease = types.Acquire(TypeIdOf<EditTarget>());
        return lease && ParsePropertyPath(lease.Value(), StringView("level"), levelPath) &&
               ParsePropertyPath(lease.Value(), StringView("title"), titlePath) &&
               ParsePropertyPath(lease.Value(), StringView("partner"), partnerPath) &&
               editing.Start();
    }

    RootRef<EditTarget> Make(int32 level) noexcept {
        auto created = registry.NewObject<EditTarget>(access, TypeIdOf<EditTarget>(), {}, {});
        if (!created) {
            return RootRef<EditTarget>();
        }

        if (EditTarget* target = Get(created.Value().Handle())) {
            target->level = level;
        }

        return Move(created.Value());
    }

    EditTarget* Get(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<EditTarget>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    int32 LevelOf(ObjectHandle object) noexcept {
        EditTarget* target = Get(object);
        return target != nullptr ? target->level : -1;
    }

    ObjectHandle PartnerOf(ObjectHandle object) noexcept {
        EditTarget* target = Get(object);
        return target != nullptr ? target->partner.Handle() : ObjectHandle{};
    }

    bool IsAlive(ObjectHandle handle) noexcept {
        auto state = registry.InspectLifecycle(access, handle);
        return state && state.Value() == ObjectLifecycle::Alive;
    }

    // level을 기록하는 Transaction 하나를 남긴다.
    ErrorCode RecordLevel(ObjectHandle object, int64 value) noexcept {
        TransactionScope scope(History(), "Set Level");
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {object};
        return ErrorOf(EditField(registry, access, objects, levelPath.View(), field,
                                 EditChangeKind::Committed, EditOrigin::User));
    }

    // title을 기록하는 Transaction 하나를 남긴다.
    ErrorCode RecordTitle(ObjectHandle object, const char* value) noexcept {
        TransactionScope scope(History(), "Set Title");
        FieldValue field(allocator);
        field.kind = ValueKind::Utf8String;
        if (!field.string.TryAssign(StringView(value))) {
            return ErrorCode::OutOfMemory;
        }

        const ObjectHandle objects[] = {object};
        return ErrorOf(EditField(registry, access, objects, titlePath.View(), field,
                                 EditChangeKind::Committed, EditOrigin::User));
    }

    // partner를 기록하는 Transaction 하나를 남긴다.
    ErrorCode RecordPartner(ObjectHandle object, ObjectHandle partner) noexcept {
        TransactionScope scope(History(), "Set Partner");
        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = partner;
        const ObjectHandle objects[] = {object};
        return ErrorOf(EditField(registry, access, objects, partnerPath.View(), field,
                                 EditChangeKind::Committed, EditOrigin::User));
    }

    // 교체 구간 안에서 RemapObjects를 부른다(구간은 닫고 돌려준다).
    Result<ObjectRemapOutcome> Remap(const ObjectRemapInput& input) noexcept {
        ObjectReplaceScope scope(History());
        if (!scope.IsOpen()) {
            return Result<ObjectRemapOutcome>::Failure(scope.Error());
        }

        return History().RemapObjects(input);
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    // 기록부는 Registry보다 먼저 부서진다(선언 순서 — 상자가 ObjectAllocator를 쥔다).
    RegistryEditing editing;
    TypeRegistrationToken targetToken{};
    PropertyPathBuffer levelPath;
    PropertyPathBuffer titlePath;
    PropertyPathBuffer partnerPath;
};

// 모든 객체를 담는 시험 문서다(Fixture의 RegistryEditing을 빌린다).
class RemapDocument final : public EditDocument {
public:
    RemapDocument(Allocator& allocator, RegistryEditing& editing) noexcept
        : EditDocument(allocator, editing) {
    }

    ~RemapDocument() override {
        Stop();
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return !object.IsNull();
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Instance;
    }
};

// 선택 통지를 센다.
class RemapSelectionProbe final : public SelectionListener {
public:
    void OnSelectionChanged(const SelectionSet&, const SelectionEvent& event) noexcept override {
        ++count;
        last = event.cause;
    }

    usize count = 0;
    SelectionCause last = SelectionCause::Command;
};

// RemapObjects가 낼 결과를 정하는 구조 단계다(부른 수를 센다).
class RemapProbeStep final : public StructuralStep {
public:
    explicit RemapProbeStep(ErrorCode result) noexcept : result_(result) {
    }

    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool) noexcept override {
        return Result<void>::Success();
    }

    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }

    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        ++remapped;
        return result_ == ErrorCode::None ? Result<bool>::Success(reportChange)
                                          : Result<bool>::Failure(result_);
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

    usize remapped = 0;
    // 성공 때 바꿨다고 알릴지다.
    bool reportChange = false;

private:
    ErrorCode result_;
};

// 받은 HistoryChanged 수를 센다.
class RemapEventCount final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        historyChanged += event.kind == TransactionEventKind::HistoryChanged ? 1 : 0;
    }

    usize historyChanged = 0;
};

} // namespace

// 값 기록: 대상이 pairs면 새 handle로 바뀌고(다시 묶음) undo·redo가 새 객체에 쓴다. 옛 객체는
// 건드리지 않는다. 구간을 닫으면 HistoryChanged 한 번이다.
TEST(TransactionRemap_ValueTargetFollowsFresh) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> old = fixture.Make(1);
    REQUIRE(old.IsValid());
    REQUIRE(fixture.RecordLevel(old.Handle(), 5) == ErrorCode::None);
    RootRef<EditTarget> fresh = fixture.Make(5);
    REQUIRE(fresh.IsValid());
    RemapEventCount events;
    REQUIRE(fixture.History().AddListener(events));

    const ObjectReplacement pairs[] = {{old.Handle(), fresh.Handle()}};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, {}});
    REQUIRE(remapped);
    CHECK(remapped.Value().replaced == 1);
    CHECK(remapped.Value().rebound == 1);
    CHECK(remapped.Value().droppedFields == 0);
    CHECK(!remapped.Value().reset);
    CHECK(events.historyChanged == 1);
    REQUIRE(fixture.History().UndoCount() == 1);

    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(fresh.Handle()) == 1);
    CHECK(fixture.LevelOf(old.Handle()) == 5);
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.LevelOf(fresh.Handle()) == 5);
    fixture.History().RemoveListener(events);
}

// 참조 기록: pairs 대상은 새 handle이 되고(redo가 새 객체를 가리킴) 기록의 고정이 옮겨 가 옛 대상은
// 회수된다. ended 대상은 null이 되고(clearedReferences) 기록부는 남는다.
TEST(TransactionRemap_ReferenceRecordsFollowAndRelease) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> holder = fixture.Make(0);
    RootRef<EditTarget> other = fixture.Make(0);
    RootRef<EditTarget> oldPartner = fixture.Make(0);
    RootRef<EditTarget> ended = fixture.Make(0);
    RootRef<EditTarget> newPartner = fixture.Make(0);
    REQUIRE(holder.IsValid() && other.IsValid() && oldPartner.IsValid() && ended.IsValid() &&
            newPartner.IsValid());
    REQUIRE(fixture.RecordPartner(holder.Handle(), oldPartner.Handle()) == ErrorCode::None);
    REQUIRE(fixture.RecordPartner(other.Handle(), ended.Handle()) == ErrorCode::None);
    // undo해 두면 redo 쪽 기록이 대상을 쥔다(값 객체에서는 빠진다).
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.PartnerOf(holder.Handle()).IsNull());

    const ObjectReplacement pairs[] = {{oldPartner.Handle(), newPartner.Handle()}};
    const ObjectHandle endedHandles[] = {ended.Handle()};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(remapped.Value().replaced == 1);
    CHECK(remapped.Value().clearedReferences == 1);
    CHECK(!remapped.Value().reset);
    CHECK(fixture.History().RedoCount() == 2);

    // 옛 대상은 기록이 놓아 회수된다.
    const ObjectHandle oldHandle = oldPartner.Handle();
    oldPartner.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(!fixture.IsAlive(oldHandle));
    CHECK(fixture.IsAlive(newPartner.Handle()));

    REQUIRE(fixture.History().Redo());
    CHECK(fixture.PartnerOf(holder.Handle()) == newPartner.Handle());
    REQUIRE(fixture.History().Redo());
    CHECK(fixture.PartnerOf(other.Handle()).IsNull());
}

// ended 대상: 그 대상만 빠지고 빈 Transaction은 목록에서 빠지며(droppedTransactions) 장벽은 남은
// 적용 수에 맞춘다. 장벽 위의 것을 빼면 장벽은 그대로다.
TEST(TransactionRemap_EndedTargetDropsTransaction) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> kept = fixture.Make(1);
    RootRef<EditTarget> ended = fixture.Make(1);
    REQUIRE(kept.IsValid() && ended.IsValid());
    REQUIRE(fixture.RecordLevel(kept.Handle(), 2) == ErrorCode::None);
    REQUIRE(fixture.History().PushUndoBarrier());
    REQUIRE(fixture.RecordLevel(ended.Handle(), 3) == ErrorCode::None);
    REQUIRE(fixture.History().UndoCount() == 2);

    const ObjectHandle endedHandles[] = {ended.Handle()};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(remapped.Value().droppedTargets == 1);
    CHECK(remapped.Value().droppedTransactions == 1);
    CHECK(!remapped.Value().reset);
    CHECK(fixture.History().UndoCount() == 1);
    // 장벽(적용 1)이 그대로라 더 undo할 수 없다.
    CHECK(!fixture.History().CanUndo().allowed);
    REQUIRE(fixture.History().PopUndoBarrier());
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(kept.Handle()) == 1);
    CHECK(fixture.LevelOf(ended.Handle()) == 3);
}

// 장벽 아래의 Transaction을 빼면 장벽이 그만큼 내려가 위의 Transaction은 그대로 undo할 수 있고 그
// 뒤에서 멈춘다.
TEST(TransactionRemap_DropBelowBarrierLowersIt) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> kept = fixture.Make(1);
    RootRef<EditTarget> ended = fixture.Make(1);
    REQUIRE(kept.IsValid() && ended.IsValid());
    REQUIRE(fixture.RecordLevel(ended.Handle(), 2) == ErrorCode::None);
    REQUIRE(fixture.History().PushUndoBarrier());
    REQUIRE(fixture.RecordLevel(kept.Handle(), 3) == ErrorCode::None);

    const ObjectHandle endedHandles[] = {ended.Handle()};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
    REQUIRE(remapped);
    CHECK(remapped.Value().droppedTransactions == 1);
    REQUIRE(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().CanUndo().allowed);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(kept.Handle()) == 1);
    CHECK(!fixture.History().CanUndo().allowed);
    REQUIRE(fixture.History().PopUndoBarrier());
}

// 기록부가 쥐지 않은 객체만 바뀐 reload는 아무것도 세지 않고 구간을 닫아도 통지하지 않는다.
TEST(TransactionRemap_UnrelatedReloadDoesNotNotify) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> recorded = fixture.Make(1);
    RootRef<EditTarget> old = fixture.Make(0);
    RootRef<EditTarget> fresh = fixture.Make(0);
    RootRef<EditTarget> ended = fixture.Make(0);
    REQUIRE(recorded.IsValid() && old.IsValid() && fresh.IsValid() && ended.IsValid());
    REQUIRE(fixture.RecordLevel(recorded.Handle(), 2) == ErrorCode::None);
    RemapEventCount events;
    REQUIRE(fixture.History().AddListener(events));

    const ObjectReplacement pairs[] = {{old.Handle(), fresh.Handle()}};
    const ObjectHandle endedHandles[] = {ended.Handle()};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, endedHandles, {}});
    REQUIRE(remapped);
    const ObjectRemapOutcome& outcome = remapped.Value();
    CHECK(outcome.replaced + outcome.rebound + outcome.clearedReferences + outcome.droppedFields +
              outcome.droppedTargets + outcome.droppedTransactions ==
          0);
    CHECK(!outcome.reset);
    CHECK(events.historyChanged == 0);
    CHECK(fixture.History().UndoCount() == 1);
    fixture.History().RemoveListener(events);
}

// 새 revision v2(참조 필드 기대 타입 바꿈·나머지 그대로): 그대로인 필드(level·title)는 다시 묶여
// undo가 쓰이고, 기대 타입이 바뀐 필드(TypeMismatch)는 버리며(droppedFields 1) 빈 Transaction은
// 빠진다.
TEST(TransactionRemap_RevisedTypeRebindsOrDrops) {
    SystemAllocator allocator;
    // revision 스키마 사본은 등록부보다 오래 산다(먼저 선언).
    Array<FieldSchema> revisedFields(allocator);
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> old = fixture.Make(1);
    RootRef<EditTarget> partner = fixture.Make(0);
    REQUIRE(old.IsValid() && partner.IsValid());
    REQUIRE(fixture.RecordLevel(old.Handle(), 4) == ErrorCode::None);
    REQUIRE(fixture.RecordTitle(old.Handle(), "Renamed") == ErrorCode::None);
    REQUIRE(fixture.RecordPartner(old.Handle(), partner.Handle()) == ErrorCode::None);

    // partner의 기대 타입만 바꾼 revision(ObjectRef<Object> → ObjectRef<EditTarget>)이다. 필드를
    // 지운 revision(NotFound)은 이 시험 클래스로 등록할 수 없어(편집 hook이 필드를 가리킨다) 코어
    // UndoRebind_Rejects가 본다 — 기록부는 NotFound와 TypeMismatch를 같은 길로 버린다.
    const TypeSchema& schema = GeneratedType<EditTarget>::Schema();
    REQUIRE(revisedFields.TryAppend(schema.fields));
    for (FieldSchema& field : revisedFields) {
        if (field.id == EditTargetFieldId("partner")) {
            field.value.type = TypeIdOf<EditTarget>();
        }
    }

    TypeSchema revised = schema;
    revised.fields = revisedFields.View();
    auto next = fixture.types.RegisterRevision(fixture.targetToken, revised,
                                               GeneratedType<EditTarget>::Ops());
    REQUIRE(next);
    fixture.targetToken = next.Value();
    RootRef<EditTarget> fresh = fixture.Make(4);
    REQUIRE(fresh.IsValid());

    const ObjectReplacement pairs[] = {{old.Handle(), fresh.Handle()}};
    const TypeId revisedTypes[] = {TypeIdOf<EditTarget>()};
    auto remapped = fixture.Remap(ObjectRemapInput{pairs, {}, revisedTypes});
    REQUIRE(remapped);
    CHECK(remapped.Value().rebound == 2);
    CHECK(remapped.Value().droppedFields == 1);
    CHECK(remapped.Value().droppedTransactions == 1);
    CHECK(!remapped.Value().reset);
    REQUIRE(fixture.History().UndoCount() == 2);
    REQUIRE(fixture.History().Undo());
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(fresh.Handle()) == 1);
}

// R2 제자리 교체: pairs 없이 revisedTypes만 있으면 같은 handle 대상을 지금 형에 다시 묶는다
// (rebound — 같은 필드에 그대로 묶여도 센다). 구간을 닫으면 HistoryChanged 한 번이다.
TEST(TransactionRemap_RevisedOnlyRebindsInPlace) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> target = fixture.Make(1);
    REQUIRE(target.IsValid());
    REQUIRE(fixture.RecordLevel(target.Handle(), 6) == ErrorCode::None);
    RemapEventCount events;
    REQUIRE(fixture.History().AddListener(events));

    const TypeId revisedTypes[] = {TypeIdOf<EditTarget>()};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, {}, revisedTypes});
    REQUIRE(remapped);
    CHECK(remapped.Value().replaced == 0);
    CHECK(remapped.Value().rebound == 1);
    CHECK(remapped.Value().droppedFields == 0);
    CHECK(events.historyChanged == 1);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(target.Handle()) == 1);
    fixture.History().RemoveListener(events);
}

// 지금 없는 대상(회수된 handle)은 다시 묶지 않고 기록을 그대로 둔다(되살린 뒤 적용이 묶는다 —
// RevivedRebindTests.cpp. 수명 조회의 StaleHandle은 실패가 아니다).
TEST(TransactionRemap_AbsentTargetIsNotRebound) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> target = fixture.Make(1);
    REQUIRE(target.IsValid());
    REQUIRE(fixture.RecordLevel(target.Handle(), 6) == ErrorCode::None);
    const ObjectHandle gone = target.Handle();
    target.Reset();
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(!fixture.IsAlive(gone));

    const TypeId revisedTypes[] = {TypeIdOf<EditTarget>()};
    auto remapped = fixture.Remap(ObjectRemapInput{{}, {}, revisedTypes});
    REQUIRE(remapped);
    CHECK(remapped.Value().rebound == 0);
    CHECK(remapped.Value().droppedFields == 0);
    CHECK(!remapped.Value().reset);
    CHECK(fixture.History().UndoCount() == 1);
}

// 입력 오류는 InvalidArgument이고 아무것도 바꾸지 않는다. 구간 밖도 InvalidArgument, 빈 입력은
// 무동작 성공이다.
TEST(TransactionRemap_RejectsInvalidInput) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> first = fixture.Make(1);
    RootRef<EditTarget> second = fixture.Make(1);
    RootRef<EditTarget> third = fixture.Make(1);
    REQUIRE(first.IsValid() && second.IsValid() && third.IsValid());
    REQUIRE(fixture.RecordLevel(first.Handle(), 2) == ErrorCode::None);
    const ObjectHandle a = first.Handle();
    const ObjectHandle b = second.Handle();
    const ObjectHandle c = third.Handle();

    const ObjectReplacement valid[] = {{a, b}};
    CHECK(ErrorOf(fixture.History().RemapObjects(ObjectRemapInput{valid, {}, {}})) ==
          ErrorCode::InvalidArgument);

    const ObjectReplacement nullFrom[] = {{ObjectHandle{}, b}};
    const ObjectReplacement nullTo[] = {{a, ObjectHandle{}}};
    const ObjectReplacement sameFrom[] = {{a, b}, {a, c}};
    const ObjectReplacement sameTo[] = {{a, c}, {b, c}};
    const ObjectReplacement chained[] = {{a, b}, {b, c}};
    const ObjectReplacement self[] = {{a, a}};
    const ObjectHandle endedA[] = {a};
    const ObjectHandle endedB[] = {b};
    const ObjectHandle endedNull[] = {ObjectHandle{}};
    const ObjectRemapInput rejected[] = {
        {nullFrom, {}, {}},  {nullTo, {}, {}},    {sameFrom, {}, {}},
        {sameTo, {}, {}},    {chained, {}, {}},   {self, {}, {}},
        {valid, endedA, {}}, {valid, endedB, {}}, {{}, endedNull, {}},
    };
    for (const ObjectRemapInput& input : rejected) {
        CHECK(ErrorOf(fixture.Remap(input)) == ErrorCode::InvalidArgument);
    }

    auto empty = fixture.Remap(ObjectRemapInput{});
    REQUIRE(empty);
    CHECK(empty.Value().replaced == 0 && !empty.Value().reset);
    REQUIRE(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.History().Undo());
    CHECK(fixture.LevelOf(a) == 1);
}

// 구조 단계: 모든 단계의 RemapObjects를 부르고, Destroyed나 다른 실패면 구간 끝에 기록부를
// 비운다(통지는 Reset의 HistoryChanged 하나). 성공이면 남고, 단계가 바꿨다고 알릴 때만 통지한다.
TEST(TransactionRemap_StructuralFailureResets) {
    SystemAllocator allocator;
    struct Case {
        ErrorCode result;
        bool reportChange;
        usize historyChanged;
    };

    const Case cases[] = {
        {ErrorCode::None, false, 0},
        {ErrorCode::None, true, 1},
        {ErrorCode::Destroyed, false, 1},
        {ErrorCode::OutOfMemory, false, 1},
    };
    for (const Case& each : cases) {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<EditTarget> target = fixture.Make(1);
        REQUIRE(target.IsValid());
        RemapProbeStep* probe = nullptr;
        {
            TransactionScope scope(fixture.History(), "Probe");
            auto made = UniquePtr<RemapProbeStep>::TryMake(allocator, each.result);
            REQUIRE(made);
            probe = made.Value().Get();
            probe->reportChange = each.reportChange;
            UniquePtr<StructuralStep> owned = Move(made.Value());
            REQUIRE(fixture.History().RecordStructural(owned));
        }

        REQUIRE(fixture.History().UndoCount() == 1);
        RemapEventCount events;
        REQUIRE(fixture.History().AddListener(events));
        const ObjectHandle endedHandles[] = {target.Handle()};
        auto remapped = fixture.Remap(ObjectRemapInput{{}, endedHandles, {}});
        REQUIRE(remapped);
        CHECK(events.historyChanged == each.historyChanged);
        if (each.result == ErrorCode::None) {
            // 비운 기록부는 단계를 해제하므로 남은 때만 본다.
            CHECK(probe->remapped == 1);
            CHECK(!remapped.Value().reset);
            CHECK(fixture.History().UndoCount() == 1);
        } else {
            CHECK(remapped.Value().reset);
            CHECK(fixture.History().UndoCount() == 0);
        }

        fixture.History().RemoveListener(events);
    }
}

// 같은 구간에서 비우기가 예약된 뒤의 Remap은 걷지 않고 reset 참을 돌려준다(단계를 다시 부르지
// 않는다). 구간 끝에 한 번 비운다.
TEST(TransactionRemap_SecondRemapAfterResetIsReset) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RootRef<EditTarget> target = fixture.Make(1);
    REQUIRE(target.IsValid());
    RemapProbeStep* probe = nullptr;
    {
        TransactionScope scope(fixture.History(), "Probe");
        auto made = UniquePtr<RemapProbeStep>::TryMake(allocator, ErrorCode::Destroyed);
        REQUIRE(made);
        probe = made.Value().Get();
        UniquePtr<StructuralStep> owned = Move(made.Value());
        REQUIRE(fixture.History().RecordStructural(owned));
    }

    const ObjectHandle endedHandles[] = {target.Handle()};
    const ObjectRemapInput input{{}, endedHandles, {}};
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        auto first = fixture.History().RemapObjects(input);
        REQUIRE(first);
        CHECK(first.Value().reset);
        auto second = fixture.History().RemapObjects(input);
        REQUIRE(second);
        CHECK(second.Value().reset);
        CHECK(probe->remapped == 1);
    }

    CHECK(fixture.History().UndoCount() == 0);
}

// 선택: 원소를 새 handle로 바꾸고(순서 유지) ended를 빼며 Reinstanced로 한 번 알린다. 형만 새
// revision이어도 알린다. 바뀐 것이 없으면 알리지 않는다. 구간 밖은 InvalidArgument다.
TEST(TransactionRemap_SelectionRemaps) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RemapDocument document(allocator, fixture.editing);
    REQUIRE(document.Start());
    SelectionSet& selection = document.Selection();
    RootRef<EditTarget> a = fixture.Make(0);
    RootRef<EditTarget> b = fixture.Make(0);
    RootRef<EditTarget> c = fixture.Make(0);
    RootRef<EditTarget> fresh = fixture.Make(0);
    REQUIRE(a.IsValid() && b.IsValid() && c.IsValid() && fresh.IsValid());
    const ObjectHandle picked[] = {a.Handle(), b.Handle(), c.Handle()};
    REQUIRE(selection.Apply(SelectionEdit{SelectionMode::Replace, picked}));
    RemapSelectionProbe probe;
    REQUIRE(selection.AddListener(probe));

    const ObjectReplacement pairs[] = {{a.Handle(), fresh.Handle()}};
    const ObjectHandle endedHandles[] = {b.Handle()};
    const ObjectRemapInput input{pairs, endedHandles, {}};
    CHECK(ErrorOf(selection.Remap(input)) == ErrorCode::InvalidArgument);
    CHECK(probe.count == 0);
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        auto remapped = selection.Remap(input);
        REQUIRE(remapped);
        CHECK(remapped.Value());
        auto again = selection.Remap(input);
        REQUIRE(again);
        CHECK(!again.Value());
        const TypeId revisedTypes[] = {TypeIdOf<EditTarget>()};
        auto revised = selection.Remap(ObjectRemapInput{{}, {}, revisedTypes});
        REQUIRE(revised);
        CHECK(revised.Value());
    }

    CHECK(probe.count == 2);
    CHECK(probe.last == SelectionCause::Reinstanced);
    REQUIRE(selection.Count() == 2);
    CHECK(selection.Elements()[0] == fresh.Handle());
    CHECK(selection.Elements()[1] == c.Handle());
    selection.RemoveListener(probe);
}

// 선택 비우기(ScriptRuntime 32.128절 b-D8 — reload 결과 미완의 물러나기): 구간 밖은
// InvalidArgument, 구간 안에서 기록 없이 비우고 Reinstanced로 한 번 알린다. 빈 선택은 알리지
// 않는다.
TEST(TransactionRemap_SelectionClearReinstanced) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RemapDocument document(allocator, fixture.editing);
    REQUIRE(document.Start());
    SelectionSet& selection = document.Selection();
    RootRef<EditTarget> a = fixture.Make(0);
    RootRef<EditTarget> b = fixture.Make(0);
    REQUIRE(a.IsValid() && b.IsValid());
    const ObjectHandle picked[] = {a.Handle(), b.Handle()};
    REQUIRE(selection.Apply(SelectionEdit{SelectionMode::Replace, picked}));
    const usize recorded = fixture.History().UndoCount();
    RemapSelectionProbe probe;
    REQUIRE(selection.AddListener(probe));

    CHECK(ErrorOf(selection.ClearReinstanced()) == ErrorCode::InvalidArgument);
    CHECK(selection.Count() == 2);
    CHECK(probe.count == 0);
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        auto cleared = selection.ClearReinstanced();
        REQUIRE(cleared);
        CHECK(cleared.Value());
        auto again = selection.ClearReinstanced();
        REQUIRE(again);
        CHECK(!again.Value());
    }

    CHECK(selection.Count() == 0);
    CHECK(probe.count == 1);
    CHECK(probe.last == SelectionCause::Reinstanced);
    CHECK(fixture.History().UndoCount() == recorded);
    selection.RemoveListener(probe);
}

// 선택: 새 handle이 이미 원소면 옛 자리를 빼고 새 handle의 자리를 지킨다.
TEST(TransactionRemap_SelectionKeepsExistingFresh) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RemapDocument document(allocator, fixture.editing);
    REQUIRE(document.Start());
    SelectionSet& selection = document.Selection();
    RootRef<EditTarget> old = fixture.Make(0);
    RootRef<EditTarget> other = fixture.Make(0);
    RootRef<EditTarget> fresh = fixture.Make(0);
    REQUIRE(old.IsValid() && other.IsValid() && fresh.IsValid());
    const ObjectHandle picked[] = {old.Handle(), other.Handle(), fresh.Handle()};
    REQUIRE(selection.Apply(SelectionEdit{SelectionMode::Replace, picked}));

    const ObjectReplacement pairs[] = {{old.Handle(), fresh.Handle()}};
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        auto remapped = selection.Remap(ObjectRemapInput{pairs, {}, {}});
        REQUIRE(remapped);
        CHECK(remapped.Value());
    }

    REQUIRE(selection.Count() == 2);
    CHECK(selection.Elements()[0] == other.Handle());
    CHECK(selection.Elements()[1] == fresh.Handle());
}

// 선택 단계: 기록된 앞·뒤 목록의 handle도 바뀌어 undo·redo가 새 handle을 선택한다.
TEST(TransactionRemap_SelectionStepFollowsFresh) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RemapDocument document(allocator, fixture.editing);
    REQUIRE(document.Start());
    SelectionSet& selection = document.Selection();
    RootRef<EditTarget> old = fixture.Make(0);
    RootRef<EditTarget> fresh = fixture.Make(0);
    REQUIRE(old.IsValid() && fresh.IsValid());
    {
        TransactionScope scope(fixture.History(), "Select");
        const ObjectHandle picked[] = {old.Handle()};
        REQUIRE(selection.Apply(SelectionEdit{SelectionMode::Replace, picked}));
    }

    REQUIRE(fixture.History().UndoCount() == 1);
    const ObjectReplacement pairs[] = {{old.Handle(), fresh.Handle()}};
    const ObjectRemapInput input{pairs, {}, {}};
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        REQUIRE(fixture.History().RemapObjects(input));
        REQUIRE(selection.Remap(input));
    }

    CHECK(selection.Count() == 1 && selection.Elements()[0] == fresh.Handle());
    REQUIRE(fixture.History().Undo());
    CHECK(selection.Count() == 0);
    REQUIRE(fixture.History().Redo());
    CHECK(selection.Count() == 1 && selection.Elements()[0] == fresh.Handle());
    // 선택 단계가 집합을 가리키므로 문서보다 먼저 기록부를 비운다(18.4절 수명).
    REQUIRE(fixture.History().Reset());
}

// 선택 단계: 기록된 목록의 ended handle은 빠진다(기록부는 남는다 — 선택은 내용이 아니다).
TEST(TransactionRemap_SelectionStepDropsEnded) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    RemapDocument document(allocator, fixture.editing);
    REQUIRE(document.Start());
    SelectionSet& selection = document.Selection();
    RootRef<EditTarget> ended = fixture.Make(0);
    RootRef<EditTarget> kept = fixture.Make(0);
    REQUIRE(ended.IsValid() && kept.IsValid());
    {
        TransactionScope scope(fixture.History(), "Select");
        const ObjectHandle picked[] = {ended.Handle(), kept.Handle()};
        REQUIRE(selection.Apply(SelectionEdit{SelectionMode::Replace, picked}));
    }

    const ObjectHandle endedHandles[] = {ended.Handle()};
    const ObjectRemapInput input{{}, endedHandles, {}};
    {
        ObjectReplaceScope scope(fixture.History());
        REQUIRE(scope.IsOpen());
        auto remapped = fixture.History().RemapObjects(input);
        REQUIRE(remapped);
        CHECK(!remapped.Value().reset);
        REQUIRE(selection.Remap(input));
    }

    CHECK(selection.Count() == 1 && selection.Elements()[0] == kept.Handle());
    REQUIRE(fixture.History().UndoCount() == 1);
    REQUIRE(fixture.History().Undo());
    CHECK(selection.Count() == 0);
    REQUIRE(fixture.History().Redo());
    CHECK(selection.Count() == 1 && selection.Elements()[0] == kept.Handle());
    REQUIRE(fixture.History().Reset());
}

} // namespace transaction_remap_tests_file
