#include <ReflectionTestFixtures/EditFixture.generated.h>
#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 통지 시험이다(Docs/Design/ChangeNotification.ko.md CN3a — CN-D16–CN-D19·CN-D27): 다중 선택
// 순서(같은 값 제외 → CanEdit → 관찰자 Before → 객체·항목마다 BeforeEdit → 쓰기 → AfterEdit →
// 관찰자 After), EditChange 칸(최상위 필드·항목 순번·항목 종류·출처·객체 순번·객체 수·쓰기 결과),
// 짝 불변식(BeforeEdit 실패의 cancelled After), 부분 실패의 outcome, CanEdit 거부, 관찰자 발행 중
// 추가·제거, hook 칸의 등록 상속(기반 private hook·이름 가림), EditField의 setter
// 경유(Apply·통지)와 같은 값 제외, Interactive(Begin의 Before 한 번·갱신·Commit·Cancel의 setter
// 없는 되쓰기·끝내지 않은 소멸·강한 참조 필드·Discard된 객체 건너뛰기·진행 중 다른 편집 Busy).
// CN3b(CN-D28): undo 기록·적용(교환 — 같은 기록 재적용이 redo, 교환 → Apply → AfterUndo → 관찰자
// OnUndoApplied → 필드 통지, 대상별 원자 실패, 인자 거부, 적용 중 표시·중첩 Busy).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::EditHider;
using reflection_fixture::EditHookCall;
using reflection_fixture::EditHookLog;
using reflection_fixture::EditHookName;
using reflection_fixture::EditTarget;
using reflection_fixture::EditTargetChild;
using reflection_fixture::NotifyCached;
using reflection_fixture::NotifyStyle;
using reflection_fixture::NotifyWidget;
using reflection_fixture::ValidRange;

namespace edit_objects_tests_file {

namespace {

constexpr usize MaxObserved = 16;
constexpr usize MaxObservedObjects = 4;
// NotifyWidget::grid의 마지막 칸이다(heap 상자 필드 시험).
constexpr usize GridLast = reflection_fixture::GridCells - 1;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

Guid IdOf(TypeRegistry& types, TypeId type, const char* name) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

enum class ObservedCall : uint8 {
    Before,
    After,
    Cancelled,
    Undo
};

// 관찰자 발행 하나의 기록이다(결과는 앞 MaxObservedObjects개).
struct Observed {
    ObservedCall call = ObservedCall::Before;
    EditChangeKind kind = EditChangeKind::General;
    EditOrigin origin = EditOrigin::User;
    usize objects = 0;
    usize items = 0;
    usize results = 0;
    EditObjectResult result[MaxObservedObjects] = {};
    // OnUndoApplied의 undo 수와 객체마다 되쓴 필드 수·previous 수다.
    usize undo = 0;
    usize undoFields[MaxObservedObjects] = {};
    usize undoPrevious[MaxObservedObjects] = {};
    // 편집 진입점 호출 번호다(EditBatch::serial).
    uint64 serial = 0;
};

// 관찰자다. onBefore·onUndo가 있으면 OnBeforeEdit·OnUndoApplied 안에서 부른다(발행 중 추가·제거·
// 재진입).
class Recorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        Push(ObservedCall::Before, batch);
        if (onBefore) {
            onBefore(onBeforeUser);
        }
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        Push(ObservedCall::After, batch);
        if (onAfter) {
            onAfter(onAfterUser);
        }
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        Push(ObservedCall::Cancelled, batch);
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        Push(ObservedCall::Undo, batch);
        if (onUndo) {
            onUndo(onUndoUser, batch);
        }
    }

    usize Count(ObservedCall call) const noexcept {
        usize found = 0;
        for (usize index = 0; index < count; ++index) {
            found += calls[index].call == call ? 1 : 0;
        }

        return found;
    }

    Observed calls[MaxObserved] = {};
    usize count = 0;
    void (*onBefore)(void* user) noexcept = nullptr;
    void* onBeforeUser = nullptr;
    void (*onAfter)(void* user) noexcept = nullptr;
    void* onAfterUser = nullptr;
    void (*onUndo)(void* user, const EditBatch& batch) noexcept = nullptr;
    void* onUndoUser = nullptr;

private:
    void Push(ObservedCall call, const EditBatch& batch) noexcept {
        if (count == MaxObserved) {
            return;
        }

        Observed& observed = calls[count++];
        observed.call = call;
        observed.kind = batch.kind;
        observed.origin = batch.origin;
        observed.objects = batch.objects.Size();
        observed.items = batch.items.Size();
        observed.results = batch.results.Size();
        for (usize index = 0; index < batch.results.Size() && index < MaxObservedObjects; ++index) {
            observed.result[index] = batch.results[index];
        }

        observed.serial = batch.serial;
        observed.undo = batch.undo.Size();
        for (usize index = 0; index < batch.undo.Size() && index < MaxObservedObjects; ++index) {
            observed.undoFields[index] = batch.undo[index].fields.Size();
            observed.undoPrevious[index] = batch.undo[index].previous.Size();
        }
    }
};

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x45444954, 1}),
          observers(allocator_) {
    }

    ~Fixture() {
        registry.SetEditObservers(nullptr);
    }

    bool Start() noexcept {
        if (!GeneratedType<EditTarget>::Register(types) ||
            !GeneratedType<EditTargetChild>::Register(types) ||
            !GeneratedType<EditHider>::Register(types) ||
            !GeneratedType<ValidRange>::Register(types) ||
            !GeneratedType<NotifyStyle>::Register(types) ||
            !GeneratedType<NotifyCached>::Register(types) ||
            !GeneratedType<NotifyWidget>::Register(types)) {
            return false;
        }

        const TypeId target = TypeIdOf<EditTarget>();
        level = IdOf(types, target, "level");
        title = IdOf(types, target, "title");
        partner = IdOf(types, target, "partner");
        registry.SetEditObservers(&observers);
        return Parse("level", levelPath) && Parse("title", titlePath) &&
               Parse("partner", partnerPath);
    }

    bool Parse(const char* text, PropertyPathBuffer& out) noexcept {
        auto lease = types.Acquire(TypeIdOf<EditTarget>());
        return lease && ParsePropertyPath(lease.Value(), StringView(text), out);
    }

    // T를 만들고 hook 기록을 건다.
    template <class T>
    RootRef<T> Make(int32 level_ = 0) noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        if (!created) {
            return RootRef<T>();
        }

        if (EditTarget* target = Get(created.Value().Handle())) {
            target->log = &log;
            target->level = level_;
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

    FieldValue Int(int64 value) noexcept {
        FieldValue out(allocator);
        out.kind = ValueKind::Int32;
        out.signedInteger = value;
        return out;
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    EditObservers observers;
    EditHookLog log;
    Guid level{};
    Guid title{};
    Guid partner{};
    PropertyPathBuffer levelPath;
    PropertyPathBuffer titlePath;
    PropertyPathBuffer partnerPath;
};

// 쓰기 콜백 문맥이다: level을 value로 경로 쓰기(setter 경유)한다. states가 있으면 객체 순번의
// 결과를 그대로 돌려준다(부분 실패 시험 — 쓰지 않는다).
struct LevelWrite {
    Fixture& fixture;
    int64 value = 0;
    const EditWrite* states = nullptr;
    uint32 calls = 0;
};

EditWrite WriteLevel(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<LevelWrite*>(user);
    ++write.calls;
    if (write.states) {
        return write.states[objectIndex];
    }

    const FieldValue value = write.fixture.Int(write.value);
    if (auto written = PathWrite(write.fixture.registry, write.fixture.access, object,
                                 write.fixture.levelPath.View(), value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// 쓰기 콜백 문맥이다: level과 partner를 함께 쓴다.
struct PartnerWrite {
    Fixture& fixture;
    int64 level = 0;
    ObjectHandle partner{};
};

EditWrite WritePartner(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<PartnerWrite*>(user);
    Fixture& fixture = write.fixture;
    FieldValue partner(fixture.allocator);
    partner.kind = ValueKind::ObjectReference;
    partner.reference = write.partner;
    auto written = PathWrite(fixture.registry, fixture.access, object, fixture.levelPath.View(),
                             fixture.Int(write.level));
    if (written) {
        written = PathWrite(fixture.registry, fixture.access, object, fixture.partnerPath.View(),
                            partner);
    }

    if (!written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// hook 기록 index의 칸을 본다.
void CheckCall(const EditHookCall& call, EditHookName hook, ObjectHandle object, Guid field,
               uint32 pathIndex, uint32 objectIndex, uint32 batchSize) noexcept {
    CHECK(call.hook == hook);
    CHECK(call.object == object);
    CHECK(call.memberField == field);
    CHECK(call.pathIndex == pathIndex);
    CHECK(call.objectIndex == objectIndex);
    CHECK(call.batchSize == batchSize);
}

} // namespace

// 다중 선택 두 객체(기반·파생 — 파생은 기반 private hook을 등록에서 물려받는다) × 항목 둘(level
// Committed·title ResetToDefault): CanEdit 넷 → 관찰자 Before → BeforeEdit 넷(객체 순서, 항목 순서,
// 쓰기 전 값) → 쓰기 → AfterEdit 넷(쓰기 뒤 값·Written·changed) → 관찰자 After(객체별 결과).
TEST(EditObjects_OrderAndChangeFields) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto first = fixture.Make<EditTarget>(1);
    auto second = fixture.Make<EditTargetChild>(2);
    REQUIRE(!first.Handle().IsNull() && !second.Handle().IsNull());
    const ObjectHandle objects[] = {first.Handle(), second.Handle()};
    const EditItem items[] = {
        {fixture.levelPath.View(), EditChangeKind::Committed},
        {fixture.titlePath.View(), EditChangeKind::Committed | EditChangeKind::ResetToDefault}};
    LevelWrite write{fixture, 9};
    auto edited = EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::Tool},
                              &WriteLevel, &write);
    REQUIRE(edited);
    CHECK(edited.Value().written == 2);
    CHECK(edited.Value().partial == 0 && edited.Value().failed == 0);
    CHECK(edited.Value().unchanged == 0 && edited.Value().firstError == ErrorCode::None);
    CHECK(write.calls == 2);

    const EditHookLog& log = fixture.log;
    REQUIRE(log.count == 12 && !log.overflow);
    for (usize index = 0; index < 4; ++index) {
        CHECK(log.calls[index].hook == EditHookName::CanEdit);
    }

    CHECK(log.calls[0].memberField == fixture.level && log.calls[1].memberField == fixture.title);
    // BeforeEdit: 객체 0의 항목 0·1, 객체 1의 항목 0·1 — 쓰기 전 값.
    CheckCall(log.calls[4], EditHookName::Before, objects[0], fixture.level, 0, 0, 2);
    CheckCall(log.calls[5], EditHookName::Before, objects[0], fixture.title, 1, 0, 2);
    CheckCall(log.calls[6], EditHookName::Before, objects[1], fixture.level, 0, 1, 2);
    CheckCall(log.calls[7], EditHookName::Before, objects[1], fixture.title, 1, 1, 2);
    CHECK(log.calls[4].levelSeen == 1 && log.calls[6].levelSeen == 2);
    CHECK(log.calls[4].kind == EditChangeKind::Committed);
    CHECK(log.calls[5].kind == (EditChangeKind::Committed | EditChangeKind::ResetToDefault));
    CHECK(log.calls[4].origin == EditOrigin::Tool);
    // AfterEdit: 쓰기 뒤 값·결과.
    CheckCall(log.calls[8], EditHookName::After, objects[0], fixture.level, 0, 0, 2);
    CheckCall(log.calls[9], EditHookName::After, objects[0], fixture.title, 1, 0, 2);
    CheckCall(log.calls[10], EditHookName::After, objects[1], fixture.level, 0, 1, 2);
    CheckCall(log.calls[11], EditHookName::After, objects[1], fixture.title, 1, 1, 2);
    for (usize index = 8; index < 12; ++index) {
        CHECK(log.calls[index].levelSeen == 9);
        CHECK(log.calls[index].write == EditWriteState::Written);
        CHECK(log.calls[index].changed && !log.calls[index].cancelled);
        CHECK(log.calls[index].result == ErrorCode::None);
    }

    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0].call == ObservedCall::Before);
    CHECK(recorder.calls[0].objects == 2 && recorder.calls[0].items == 2);
    CHECK(recorder.calls[0].results == 0 && recorder.calls[0].origin == EditOrigin::Tool);
    CHECK(recorder.calls[0].kind == EditChangeKind::General);
    CHECK(recorder.calls[1].call == ObservedCall::After && recorder.calls[1].results == 2);
    CHECK(recorder.calls[1].result[0].object == objects[0]);
    CHECK(recorder.calls[1].result[1].write == EditWriteState::Written);
    // setter 경유 쓰기라 Apply가 불렸다(파생은 기반의 setter·Apply를 물려받는다).
    CHECK(fixture.Get(objects[0])->shownLevel == 9 && fixture.Get(objects[1])->shownLevel == 9);
}

// EditField: 지금 값이 같은 객체는 빠지고(unchanged — hook·관찰자에 들어가지 않는다, 객체 순번·
// 객체 수는 남은 객체 기준), 나머지는 setter 경유(Apply 한 번·Notify 필드 통지 한 번)다. 모두
// 같으면 아무것도 하지 않고 Success다.
TEST(EditField_SkipsSameValuesAndWritesThroughSetter) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(5);
    auto c = fixture.Make<EditTarget>(3);
    const ObjectHandle objects[] = {a.Handle(), b.Handle(), c.Handle()};
    uint32 notified = 0;
    auto subscribed = fixture.registry.TrySubscribeAll(
        fixture.access, objects[0],
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid field) noexcept {
            notified += field == fixture.level ? 1 : 0;
        }));
    REQUIRE(subscribed);

    const FieldValue five = fixture.Int(5);
    auto edited = EditField(fixture.registry, fixture.access, objects, fixture.levelPath.View(),
                            five, EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 2 && edited.Value().unchanged == 1);
    CHECK(fixture.Get(objects[0])->level == 5 && fixture.Get(objects[2])->level == 5);
    CHECK(fixture.Get(objects[0])->syncs == 1 && fixture.Get(objects[1])->syncs == 0);
    CHECK(fixture.Get(objects[2])->shownLevel == 5);
    CHECK(notified == 1);
    REQUIRE(fixture.log.Count(EditHookName::Before) == 2);
    for (usize index = 0; index < fixture.log.count; ++index) {
        const EditHookCall& call = fixture.log.calls[index];
        CHECK(call.object != objects[1]);
        if (call.hook != EditHookName::CanEdit) {
            CHECK(call.batchSize == 2);
            CHECK(call.objectIndex == (call.object == objects[0] ? 0u : 1u));
        }
    }

    CHECK(recorder.count == 2 && recorder.calls[0].objects == 2);

    fixture.log.Clear();
    recorder.count = 0;
    auto again = EditField(fixture.registry, fixture.access, objects, fixture.levelPath.View(),
                           five, EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(again);
    CHECK(again.Value().unchanged == 3 && again.Value().written == 0);
    CHECK(fixture.log.count == 0 && recorder.count == 0);
}

// CanEdit이 한 객체라도 거부하면 Unsupported이고 아무것도 하지 않는다(관찰자·BeforeEdit·쓰기 없음).
TEST(EditObjects_CanEditRejectsWholeEdit) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    fixture.Get(b.Handle())->locked = true;
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 7};
    auto edited = EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              &WriteLevel, &write);
    CHECK(ErrorOf(edited) == ErrorCode::Unsupported);
    CHECK(write.calls == 0 && recorder.count == 0);
    CHECK(fixture.log.Count(EditHookName::Before) == 0);
    CHECK(fixture.log.Count(EditHookName::After) == 0);
    CHECK(fixture.Get(objects[0])->level == 1 && fixture.Get(objects[1])->level == 2);
}

// 쓰기 전 검증 질의(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.7절): CanEditTargets는
// 처음 거부한 대상의 색인을 내고 hook·관찰자를 부르지 않는다(BeforeEdit 없음). PathCheckWrite는
// PathWrite와 같은 검증(ReadOnly는 Unsupported·ReadOnly, 값 종류 TypeMismatch — setter 있는 필드는
// 받는다)을 하고 쓰지 않는다. ResolvePathFields는 마디의 필드·선언 타입·유효 플래그·setter 유무를
// 준다.
TEST(EditObjects_PreWriteQueries) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    fixture.Get(b.Handle())->locked = true;
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    auto refused =
        CanEditTargets(fixture.registry, fixture.access, objects, fixture.levelPath.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 1);
    fixture.Get(b.Handle())->locked = false;
    refused = CanEditTargets(fixture.registry, fixture.access, objects, fixture.levelPath.View());
    REQUIRE(refused);
    CHECK(refused.Value() == NoTargetIndex);
    CHECK(ErrorOf(CanEditTargets(fixture.registry, fixture.access, {}, fixture.levelPath.View())) ==
          ErrorCode::InvalidArgument);
    CHECK(recorder.count == 0 && fixture.log.Count(EditHookName::Before) == 0);

    FieldValue seven(allocator);
    seven.kind = ValueKind::Int32;
    seven.signedInteger = 7;
    CHECK(PathCheckWrite(fixture.registry, fixture.access, a.Handle(), fixture.levelPath.View(),
                         seven));
    CHECK(fixture.Get(a.Handle())->level == 1);
    FieldValue flag(allocator);
    flag.kind = ValueKind::Bool;
    flag.boolean = true;
    CHECK(ErrorOf(PathCheckWrite(fixture.registry, fixture.access, a.Handle(),
                                 fixture.levelPath.View(), flag)) == ErrorCode::TypeMismatch);
    PropertyPathBuffer lockedPath;
    REQUIRE(fixture.Parse("locked", lockedPath));
    PropertyPathFailure failure;
    CHECK(ErrorOf(PathCheckWrite(fixture.registry, fixture.access, a.Handle(), lockedPath.View(),
                                 flag, &failure)) == ErrorCode::Unsupported);
    CHECK(failure.reason == PropertyPathError::ReadOnly);
    CHECK(!fixture.Get(a.Handle())->locked);
    CHECK(recorder.count == 0);

    PathFieldChain chain;
    REQUIRE(ResolvePathFields(fixture.registry, fixture.access, a.Handle(),
                              fixture.levelPath.View(), chain));
    CHECK(chain.count == 1);
    CHECK(chain.fields[0]->id == fixture.level);
    CHECK(chain.owners[0] == TypeIdOf<EditTarget>());
    CHECK(chain.topSetter);
    REQUIRE(
        ResolvePathFields(fixture.registry, fixture.access, a.Handle(), lockedPath.View(), chain));
    CHECK(!chain.topSetter);
    CHECK(HasFlag(chain.effectiveFlags[0], FieldFlags::ReadOnly));
    const PathStep unknown[] = {{Guid{1, 2}}};
    CHECK(ErrorOf(ResolvePathFields(fixture.registry, fixture.access, a.Handle(),
                                    PropertyPath{unknown}, chain)) == ErrorCode::NotFound);
    CHECK(chain.count == 1);
}

// 뒤 객체의 BeforeEdit 실패: 그 오류이고 쓰지 않는다. 앞 객체의 모든 항목과 실패한 객체의 앞서
// 성공한 항목이 AfterEdit(cancelled)를 받고(짝 불변식), 관찰자는 Before → Cancelled다(After 없음).
TEST(EditObjects_BeforeFailureCancelsWithPairs) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    EditTarget* rejecting = fixture.Get(b.Handle());
    rejecting->rejectBefore = ErrorCode::InvalidArgument;
    rejecting->rejectAt = 1;
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed},
                              {fixture.titlePath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 7};
    auto edited = EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              &WriteLevel, &write);
    CHECK(ErrorOf(edited) == ErrorCode::InvalidArgument);
    CHECK(write.calls == 0);
    // Before: 객체 0의 둘, 객체 1의 둘(두 번째가 실패) — After(cancelled): 객체 0의 둘, 객체 1의
    // 하나.
    CHECK(fixture.log.Count(EditHookName::Before) == 4);
    REQUIRE(fixture.log.Count(EditHookName::After) == 3);
    usize afterFirst = 0;
    usize afterSecond = 0;
    for (usize index = 0; index < fixture.log.count; ++index) {
        const EditHookCall& call = fixture.log.calls[index];
        if (call.hook != EditHookName::After) {
            continue;
        }

        CHECK(call.cancelled && call.write == EditWriteState::NotWritten && !call.changed);
        afterFirst += call.object == objects[0] ? 1 : 0;
        if (call.object == objects[1]) {
            ++afterSecond;
            CHECK(call.pathIndex == 0);
        }
    }

    CHECK(afterFirst == 2 && afterSecond == 1);
    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0].call == ObservedCall::Before);
    CHECK(recorder.calls[1].call == ObservedCall::Cancelled);
    CHECK(fixture.Get(objects[0])->level == 1);
}

// 쓰기 실패는 그 객체만이다: Written·Partial(오류 포함)·NotWritten(오류)가 outcome의
// written·partial· failed·firstError와 AfterEdit·관찰자 결과로 간다(Success).
TEST(EditObjects_PartialWritesReportPerObject) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>();
    auto b = fixture.Make<EditTarget>();
    auto c = fixture.Make<EditTarget>();
    const ObjectHandle objects[] = {a.Handle(), b.Handle(), c.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    const EditWrite states[] = {{EditWriteState::Written, true, ErrorCode::None},
                                {EditWriteState::Partial, true, ErrorCode::Unsupported},
                                {EditWriteState::NotWritten, false, ErrorCode::TypeMismatch}};
    LevelWrite write{fixture, 0, states};
    auto edited = EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              &WriteLevel, &write);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1 && edited.Value().partial == 1);
    CHECK(edited.Value().failed == 1);
    CHECK(edited.Value().firstError == ErrorCode::Unsupported);
    REQUIRE(fixture.log.Count(EditHookName::After) == 3);
    for (usize index = 0; index < fixture.log.count; ++index) {
        const EditHookCall& call = fixture.log.calls[index];
        if (call.hook != EditHookName::After) {
            continue;
        }

        CHECK(call.write == states[call.objectIndex].state);
        CHECK(call.changed == states[call.objectIndex].changed);
        CHECK(call.result == states[call.objectIndex].error);
        CHECK(!call.cancelled);
    }

    REQUIRE(recorder.count == 2 && recorder.calls[1].results == 3);
    CHECK(recorder.calls[1].result[1].write == EditWriteState::Partial);
    CHECK(recorder.calls[1].result[2].result == ErrorCode::TypeMismatch);
}

namespace {

struct ObserverChange {
    EditObservers* observers = nullptr;
    EditObserver* remove = nullptr;
    EditObserver* add = nullptr;
};

void ChangeObservers(void* user) noexcept {
    auto& change = *static_cast<ObserverChange*>(user);
    if (change.remove) {
        change.observers->Remove(*change.remove);
        change.remove = nullptr;
    }

    if (change.add) {
        CHECK(change.observers->Add(*change.add));
        change.add = nullptr;
    }
}

} // namespace

// 관찰자 발행 중 제거는 즉시이고(그 편집의 나머지 콜백을 받지 않는다), 추가는 이번 편집에 들어가지
// 않는다(Before를 받지 않았으니 After도 없다) — 다음 편집부터 받는다. 같은 관찰자 두 번 Add는
// InvalidArgument다.
TEST(EditObjects_ObserversAddedOrRemovedDuringDispatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder first;
    Recorder removed;
    Recorder added;
    REQUIRE(fixture.observers.Add(first));
    REQUIRE(fixture.observers.Add(removed));
    CHECK(ErrorOf(fixture.observers.Add(first)) == ErrorCode::InvalidArgument);
    ObserverChange change{&fixture.observers, &removed, &added};
    first.onBefore = &ChangeObservers;
    first.onBeforeUser = &change;
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 4};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    CHECK(first.count == 2);
    CHECK(removed.count == 0);
    CHECK(added.count == 0);
    CHECK(fixture.observers.Count() == 2);

    write.value = 6;
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    CHECK(first.count == 4 && added.count == 2 && removed.count == 0);
    CHECK(added.calls[0].call == ObservedCall::Before &&
          added.calls[1].call == ObservedCall::After);
}

// 이름 가림(EditHider — 다른 매개변수의 BeforeEdit·CanEdit)은 hook이 아니고 칸은 기반 레코드에서
// 물려받는다: 기반 hook이 불리고 가린 함수는 불리지 않는다.
TEST(EditObjects_HiddenHookNamesInheritBaseHooks) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto hider = fixture.Make<EditHider>(1);
    REQUIRE(!hider.Handle().IsNull());
    const ObjectHandle objects[] = {hider.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 3};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 1);
    CHECK(fixture.log.Count(EditHookName::Before) == 1);
    CHECK(fixture.log.Count(EditHookName::After) == 1);
    auto borrowed = fixture.registry.Resolve<EditHider>(fixture.access, objects[0]);
    REQUIRE(borrowed);
    auto target = borrowed.Value().Get();
    REQUIRE(target);
    CHECK(target.Value()->hidden == 0);
}

// 인자·문맥 오류: 빈 객체·항목·경로, 쓰기 콜백 없음은 InvalidArgument, Discard된 객체는 타입 조회
// 오류다(아무것도 하지 않는다).
TEST(EditObjects_RejectsInvalidRequests) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto gone = fixture.Make<EditTarget>(2);
    const ObjectHandle objects[] = {a.Handle(), gone.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    const EditItem empty[] = {{PropertyPath{}, EditChangeKind::Committed}};
    LevelWrite write{fixture, 7};
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {{}, items, EditOrigin::User},
                              &WriteLevel, &write)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, {}, EditOrigin::User},
                              &WriteLevel, &write)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, empty, EditOrigin::User},
                              &WriteLevel, &write)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              nullptr, &write)) == ErrorCode::InvalidArgument);
    REQUIRE(fixture.registry.Discard(fixture.access, objects[1]));
    CHECK(!EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                       &WriteLevel, &write));
    CHECK(write.calls == 0 && recorder.count == 0);
    CHECK(fixture.log.Count(EditHookName::Before) == 0);
    CHECK(fixture.Get(objects[0])->level == 1);
}

// Interactive: Begin이 CanEdit·관찰자 Before·BeforeEdit(Interactive)를 한 번, Update마다
// BeforeEdit → 쓰기 → AfterEdit(Interactive)·관찰자 After(Before는 다시 없음), Commit이 Committed로
// 끝낸다. 진행 중 그 Registry의 다른 편집·Interactive는 Busy, 끝난 뒤 Update는 InvalidArgument다.
TEST(InteractiveEdit_UpdateAndCommit) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTargetChild>(2);
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 4};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    CHECK(edit.IsActive());
    CHECK(fixture.log.Count(EditHookName::Before) == 2);
    CHECK(recorder.count == 1 && recorder.calls[0].kind == EditChangeKind::Interactive);

    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              &WriteLevel, &write)) == ErrorCode::Busy);
    CHECK(ErrorOf(InteractiveEdit::Begin(fixture.registry, fixture.access,
                                         {objects, items, EditOrigin::User})) == ErrorCode::Busy);
    CHECK(write.calls == 0);

    REQUIRE(edit.Update(&WriteLevel, &write));
    write.value = 6;
    auto updated = edit.Update(&WriteLevel, &write);
    REQUIRE(updated);
    CHECK(updated.Value().written == 2);
    CHECK(fixture.Get(objects[1])->level == 6);
    CHECK(recorder.Count(ObservedCall::Before) == 1);
    CHECK(recorder.Count(ObservedCall::After) == 2);
    CHECK(recorder.calls[2].kind == EditChangeKind::Interactive);

    write.value = 8;
    auto committed = edit.Commit(&WriteLevel, &write);
    REQUIRE(committed);
    CHECK(!edit.IsActive());
    CHECK(fixture.Get(objects[0])->level == 8 && fixture.Get(objects[0])->shownLevel == 8);
    REQUIRE(recorder.count == 4);
    CHECK(recorder.calls[3].call == ObservedCall::After);
    CHECK(recorder.calls[3].kind == EditChangeKind::Committed);
    // 짝: Begin 2(열린 짝 — 첫 Update가 BeforeEdit를 생략하고 닫는다) + 둘째 Update 2 + Commit 2 =
    // Before 6, After는 Update 2×2 + Commit 2 = 6이다 — 마지막 둘은 Committed.
    CHECK(fixture.log.Count(EditHookName::Before) == 6);
    CHECK(fixture.log.Count(EditHookName::After) == 6);
    CHECK(fixture.log.calls[fixture.log.count - 1].kind == EditChangeKind::Committed);
    CHECK(fixture.log.calls[fixture.log.count - 1].hook == EditHookName::After);
    CHECK(ErrorOf(edit.Update(&WriteLevel, &write)) == ErrorCode::InvalidArgument);
    CHECK(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                      &WriteLevel, &write));
}

// Cancel은 시작 값(메모리 값)을 setter 없이 되쓴다: Apply를 부르고 Notify 필드는 통지 한 번, 닫힌
// 짝을 다시 연 BeforeEdit와 AfterEdit(cancelled — 되돌린 뒤 값), 관찰자 Cancelled다. 끝내지 않고
// 소멸해도 같다.
TEST(InteractiveEdit_CancelRestoresStartValues) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(5);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    uint32 notified = 0;
    auto subscribed = fixture.registry.TrySubscribe(
        fixture.access, objects[0], {fixture.level},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++notified; }));
    REQUIRE(subscribed);
    LevelWrite write{fixture, 9};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WriteLevel, &write));
        EditTarget* target = fixture.Get(objects[0]);
        CHECK(target->level == 9 && target->syncs == 1 && notified == 1);
        fixture.log.Clear();
        REQUIRE(edit.Cancel());
        CHECK(!edit.IsActive());
        CHECK(target->level == 5 && target->shownLevel == 5 && target->syncs == 2);
        CHECK(notified == 2);
        // 첫 Update가 Begin의 짝을 닫았으므로 Cancel이 BeforeEdit를 다시 열고(되쓰기 전 값) 닫는다.
        REQUIRE(fixture.log.count == 2);
        CHECK(fixture.log.calls[0].hook == EditHookName::Before);
        CHECK(fixture.log.calls[0].levelSeen == 9);
        CHECK(fixture.log.calls[1].hook == EditHookName::After);
        CHECK(fixture.log.calls[1].cancelled && fixture.log.calls[1].levelSeen == 5);
        CHECK(recorder.calls[recorder.count - 1].call == ObservedCall::Cancelled);
        CHECK(ErrorOf(edit.Cancel()) == ErrorCode::InvalidArgument);
    }

    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        write.value = 11;
        REQUIRE(edit.Update(&WriteLevel, &write));
        CHECK(fixture.Get(objects[0])->level == 11);
    }

    CHECK(fixture.Get(objects[0])->level == 5);
    CHECK(recorder.calls[recorder.count - 1].call == ObservedCall::Cancelled);
    CHECK(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                      &WriteLevel, &write));
}

// Begin 실패: 모두 같은 값이면 InvalidArgument — 관찰자·BeforeEdit 없이 끝나고 Registry는 Busy가
// 아니다.
TEST(InteractiveEdit_BeginRejections) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    const auto same = [](void*, ObjectHandle, uint32) noexcept { return false; };
    CHECK(ErrorOf(InteractiveEdit::Begin(fixture.registry, fixture.access,
                                         {objects, items, EditOrigin::User}, same)) ==
          ErrorCode::InvalidArgument);
    CHECK(recorder.count == 0 && fixture.log.Count(EditHookName::Before) == 0);
    LevelWrite write{fixture, 2};
    CHECK(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                      &WriteLevel, &write));
}

// 강한 참조 필드도 끌 수 있다: Cancel이 값 필드와 함께 시작 대상으로 되돌린다. 끄는 동안 시작
// 대상이 회수됐으면 그 객체의 되쓰기는 실패이고 아무 필드도 되돌리지 않는다(쓰인 채 Committed로
// 알린다 — 사라진 객체를 건너뛰는 취소와 다르다).
TEST(InteractiveEdit_CancelRestoresReference) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(5);
    auto start = fixture.Make<EditTarget>(1);
    auto other = fixture.Make<EditTarget>(2);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed},
                              {fixture.partnerPath.View(), EditChangeKind::Committed}};
    PartnerWrite write{fixture, 9, other.Handle()};
    for (const bool losesStart : {false, true}) {
        EditTarget* target = fixture.Get(objects[0]);
        target->level = 5;
        REQUIRE(fixture.registry.SetReference(fixture.access, objects[0], target->partner,
                                              start.Handle()));
        const ObjectHandle startHandle = start.Handle();
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WritePartner, &write));
        CHECK(target->level == 9 && target->partner.Handle() == other.Handle());
        if (losesStart) {
            start.Reset();
        }

        REQUIRE(fixture.registry.Collect(fixture.access));
        recorder.count = 0;
        const ErrorCode cancelled = ErrorOf(edit.Cancel());
        CHECK(!edit.IsActive());
        if (losesStart) {
            CHECK(cancelled == ErrorCode::StaleHandle || cancelled == ErrorCode::Destroyed);
            CHECK(target->level == 9 && target->partner.Handle() == other.Handle());
            CHECK(recorder.Count(ObservedCall::After) == 1);
        } else {
            CHECK(cancelled == ErrorCode::None);
            CHECK(target->level == 5 && target->partner.Handle() == startHandle);
            CHECK(recorder.Count(ObservedCall::After) == 0);
            CHECK(recorder.Count(ObservedCall::Cancelled) == 1);
        }

        REQUIRE(fixture.registry.Collect(fixture.access));
    }
}

// EditField의 같은 값 판정은 getter 필드면 getter 값과 메모리 값 둘 다다(CN-D25): title의 getter
// 값(shownTitle)이 새 값과 같아도 메모리가 다르면 쓴다(메모리 쓰기 — setter 없는 getter 필드), 둘
// 다 같으면 뺀다.
TEST(EditField_GetterFieldComparesMemoryToo) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make<EditTarget>(1);
    EditTarget* target = fixture.Get(a.Handle());
    REQUIRE(target->title.TryAssign("memory"));
    REQUIRE(target->shownTitle.TryAssign("shown"));
    FieldValue shown(allocator);
    shown.kind = ValueKind::Utf8String;
    REQUIRE(shown.string.TryAssign("shown"));
    const ObjectHandle objects[] = {a.Handle()};
    CHECK(EditValueDiffers(fixture.registry, fixture.access, objects[0], fixture.titlePath.View(),
                           shown));
    auto edited = EditField(fixture.registry, fixture.access, objects, fixture.titlePath.View(),
                            shown, EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(edited);
    CHECK(edited.Value().written == 1 && edited.Value().unchanged == 0);
    CHECK(target->title.View() == StringView("shown"));

    auto again = EditField(fixture.registry, fixture.access, objects, fixture.titlePath.View(),
                           shown, EditChangeKind::Committed, EditOrigin::User);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 1);
}

// 갱신 중 한 객체의 BeforeEdit 실패는 그 객체만 이번 갱신에서 쓰지 않는다(성공한 항목이 없으면
// AfterEdit도 없다 — 짝이 닫힌 뒤라 Begin의 열린 짝이 아니다). Cancel은 Discard된 객체를 건너뛰고
// 나머지를 되돌린다(Success).
TEST(InteractiveEdit_PerObjectFailures) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    LevelWrite write{fixture, 3};
    REQUIRE(edit.Update(&WriteLevel, &write));
    EditTarget* rejecting = fixture.Get(objects[1]);
    rejecting->rejectBefore = ErrorCode::InvalidArgument;
    rejecting->rejectAt = 0;
    fixture.log.Clear();
    write.calls = 0;
    write.value = 7;
    auto updated = edit.Update(&WriteLevel, &write);
    REQUIRE(updated);
    CHECK(updated.Value().written == 1 && write.calls == 1);
    CHECK(fixture.Get(objects[0])->level == 7 && rejecting->level == 3);
    CHECK(fixture.log.Count(EditHookName::Before) == 2);
    CHECK(fixture.log.Count(EditHookName::After) == 1);

    rejecting->rejectBefore = ErrorCode::None;
    REQUIRE(edit.Update(&WriteLevel, &write));
    CHECK(rejecting->level == 7);
    REQUIRE(fixture.registry.Discard(fixture.access, objects[1]));
    CHECK(edit.Cancel());
    CHECK(fixture.Get(objects[0])->level == 1);
}

// Begin → Cancel(갱신 없음): Begin의 열린 짝을 Cancel이 닫는다(BeforeEdit는 다시 부르지 않는다).
TEST(InteractiveEdit_BeginThenCancelClosesOpenPair) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(4);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    REQUIRE(begun.Value().Cancel());
    REQUIRE(fixture.log.Count(EditHookName::Before) == 1);
    REQUIRE(fixture.log.Count(EditHookName::After) == 1);
    CHECK(fixture.log.calls[fixture.log.count - 1].cancelled);
    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0].call == ObservedCall::Before);
    CHECK(recorder.calls[1].call == ObservedCall::Cancelled);
    CHECK(recorder.calls[1].result[0].cancelled);
    CHECK(fixture.Get(objects[0])->level == 4);
}

// Begin 중 BeforeEdit 실패: 앞 객체에 AfterEdit(cancelled)·관찰자 Cancelled를 보내고 그 오류다.
// Registry에는 진행 중 편집이 남지 않는다.
TEST(InteractiveEdit_BeginBeforeFailureLeavesRegistryFree) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    fixture.Get(b.Handle())->rejectBefore = ErrorCode::Unsupported;
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    CHECK(ErrorOf(InteractiveEdit::Begin(fixture.registry, fixture.access,
                                         {objects, items, EditOrigin::User})) ==
          ErrorCode::Unsupported);
    CHECK(fixture.log.Count(EditHookName::Before) == 2);
    REQUIRE(fixture.log.Count(EditHookName::After) == 1);
    CHECK(fixture.log.calls[fixture.log.count - 1].object == objects[0]);
    CHECK(fixture.log.calls[fixture.log.count - 1].cancelled);
    REQUIRE(recorder.count == 2 && recorder.calls[1].call == ObservedCall::Cancelled);
    const ObjectHandle first[] = {objects[0]};
    LevelWrite write{fixture, 6};
    CHECK(EditObjects(fixture.registry, fixture.access, {first, items, EditOrigin::User},
                      &WriteLevel, &write));
    CHECK(fixture.Get(objects[0])->level == 6);
}

// Commit 중 한 객체의 BeforeEdit 실패는 그 객체만 쓰지 않고 편집은 끝난다.
TEST(InteractiveEdit_CommitPerObjectFailure) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    LevelWrite write{fixture, 3};
    REQUIRE(edit.Update(&WriteLevel, &write));
    fixture.Get(objects[1])->rejectBefore = ErrorCode::InvalidArgument;
    write.value = 9;
    auto committed = edit.Commit(&WriteLevel, &write);
    REQUIRE(committed);
    CHECK(committed.Value().written == 1);
    CHECK(!edit.IsActive());
    CHECK(fixture.Get(objects[0])->level == 9 && fixture.Get(objects[1])->level == 3);
}

namespace {

struct ReentrantEdit {
    Fixture* fixture = nullptr;
    Span<const ObjectHandle> objects{};
    Span<const EditItem> items{};
    ErrorCode result = ErrorCode::None;
};

void EditInsideBefore(void* user) noexcept {
    auto& reentrant = *static_cast<ReentrantEdit*>(user);
    LevelWrite write{*reentrant.fixture, 2};
    reentrant.result = ErrorOf(EditObjects(reentrant.fixture->registry, reentrant.fixture->access,
                                           {reentrant.objects, reentrant.items, EditOrigin::User},
                                           &WriteLevel, &write));
}

} // namespace

namespace {

// 바깥 편집의 Before에서 한 번만 다른 편집을 한다(안쪽 편집의 Before가 다시 재진입하지 않게).
struct OnceReentrant {
    Recorder* recorder = nullptr;
    ReentrantEdit edit;
};

void EditOnceInsideBefore(void* user) noexcept {
    auto& once = *static_cast<OnceReentrant*>(user);
    once.recorder->onBefore = nullptr;
    EditInsideBefore(&once.edit);
}

} // namespace

// 편집 일련번호(EditBatch::serial — SP-RF7): 편집 진입점 호출마다 새 번호이고 그 호출의 Before·
// After가 같은 번호다. 관찰자 안의 재진입 편집은 다른 번호다. Interactive는 Begin부터 Commit까지
// 같은 번호, ApplyUndo는 호출마다 새 번호다.
TEST(EditBatch_SerialPairsEntryCalls) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 3};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    write.value = 4;
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    REQUIRE(recorder.count == 4);
    CHECK(recorder.calls[0].serial != 0 && recorder.calls[0].serial == recorder.calls[1].serial);
    CHECK(recorder.calls[2].serial == recorder.calls[3].serial);
    CHECK(recorder.calls[2].serial > recorder.calls[0].serial);

    // 재진입: 바깥 Before 안의 편집이 먼저 끝나도 짝마다 번호가 다르다.
    recorder.count = 0;
    OnceReentrant reentrant{&recorder, {&fixture, objects, items}};
    recorder.onBefore = &EditOnceInsideBefore;
    recorder.onBeforeUser = &reentrant;
    write.value = 7;
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteLevel, &write));
    CHECK(reentrant.edit.result == ErrorCode::None);
    // 바깥 Before → 안쪽 Before·After → 바깥 After 순서다.
    REQUIRE(recorder.count == 4);
    CHECK(recorder.calls[0].serial == recorder.calls[3].serial);
    CHECK(recorder.calls[1].serial == recorder.calls[2].serial);
    CHECK(recorder.calls[0].serial != recorder.calls[1].serial);

    // Interactive는 Begin부터 Commit까지 같은 번호다.
    recorder.count = 0;
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    write.value = 9;
    REQUIRE(edit.Update(&WriteLevel, &write));
    REQUIRE(edit.Commit(&WriteLevel, &write));
    REQUIRE(recorder.count == 3);
    CHECK(recorder.calls[0].serial == recorder.calls[1].serial &&
          recorder.calls[1].serial == recorder.calls[2].serial);
    const uint64 interactive = recorder.calls[0].serial;

    // ApplyUndo는 호출마다 새 번호다.
    recorder.count = 0;
    DetachedValue box(fixture.registry.ObjectAllocator());
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, objects[0],
                             fixture.levelPath.View().steps[0].fieldId, box));
    const Guid fields[] = {fixture.levelPath.View().steps[0].fieldId};
    DetachedValue* const boxes[] = {&box};
    const UndoTarget targets[] = {{objects[0], fields, boxes}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    REQUIRE(recorder.count == 2);
    CHECK(recorder.calls[0].serial > interactive);
    CHECK(recorder.calls[1].serial > recorder.calls[0].serial);
}

namespace {

// 같은 편집을 After 안에서 다시 부른다(재진입 Busy 시험).
struct StepReentry {
    InteractiveEdit* edit = nullptr;
    LevelWrite* write = nullptr;
    ErrorCode update = ErrorCode::None;
    ErrorCode commit = ErrorCode::None;
    ErrorCode cancel = ErrorCode::None;
};

void StepInsideAfter(void* user) noexcept {
    auto& reentry = *static_cast<StepReentry*>(user);
    if (reentry.edit == nullptr) {
        return;
    }

    InteractiveEdit& edit = *reentry.edit;
    reentry.edit = nullptr;
    auto updated = edit.Update(&WriteLevel, reentry.write);
    reentry.update = updated ? ErrorCode::None : updated.Error();
    auto committed = edit.Commit(&WriteLevel, reentry.write);
    reentry.commit = committed ? ErrorCode::None : committed.Error();
    auto canceled = edit.Cancel();
    reentry.cancel = canceled ? ErrorCode::None : canceled.Error();
}

} // namespace

// 재진입: 갱신이 부른 관찰자 안에서 같은 편집의 Update·Commit·Cancel은 Busy이고 편집은 계속된다
// (Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.12절 — ST4d4 리뷰).
TEST(InteractiveEdit_ReentryIsBusy) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    LevelWrite first{fixture, 5};
    REQUIRE(edit.Update(&WriteLevel, &first));

    LevelWrite inner{fixture, 9};
    StepReentry reentry{&edit, &inner};
    recorder.onAfter = &StepInsideAfter;
    recorder.onAfterUser = &reentry;
    LevelWrite second{fixture, 7};
    REQUIRE(edit.Update(&WriteLevel, &second));
    recorder.onAfter = nullptr;
    CHECK(reentry.update == ErrorCode::Busy);
    CHECK(reentry.commit == ErrorCode::Busy);
    CHECK(reentry.cancel == ErrorCode::Busy);
    CHECK(inner.calls == 0);
    CHECK(edit.IsActive());
    CHECK(fixture.Get(objects[0])->level == 7);
    REQUIRE(edit.Commit(&WriteLevel, &second));
    CHECK(!edit.IsActive());
}

// 관찰자: Begin의 OnBeforeEdit 안의 다른 편집은 Busy다(진행 중 표시가 Before보다 먼저다). 드래그 중
// 제거된 관찰자와 바뀐 목록의 관찰자는 그 편집의 After·Cancelled를 받지 않는다.
TEST(InteractiveEdit_ObserversDuringDrag) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    Recorder other;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    ReentrantEdit reentrant{&fixture, objects, items};
    recorder.onBefore = &EditInsideBefore;
    recorder.onBeforeUser = &reentrant;
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    CHECK(reentrant.result == ErrorCode::Busy);
    CHECK(fixture.Get(objects[0])->level == 1);

    fixture.observers.Remove(recorder);
    LevelWrite write{fixture, 5};
    REQUIRE(edit.Update(&WriteLevel, &write));
    CHECK(recorder.count == 1);

    EditObservers swapped(allocator);
    REQUIRE(swapped.Add(other));
    fixture.registry.SetEditObservers(&swapped);
    REQUIRE(edit.Commit(&WriteLevel, &write));
    CHECK(other.count == 0 && recorder.count == 1);
    fixture.registry.SetEditObservers(&fixture.observers);
}

namespace {

EditWrite WriteLockedAndTitle(void* user, ObjectHandle object, uint32) noexcept {
    auto& fixture = *static_cast<Fixture*>(user);
    EditTarget* target = fixture.Get(object);
    if (!target) {
        return EditWrite{EditWriteState::NotWritten, false, ErrorCode::StaleHandle};
    }

    target->locked = true;
    if (!target->title.TryAssign("drag")) {
        return EditWrite{EditWriteState::Partial, true, ErrorCode::OutOfMemory};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

} // namespace

// Cancel의 되쓰기는 ReadOnly 필드(locked)도 되돌리고, 시작 값은 getter 값이 아니라 메모리 값이다
// (title — Apply 없는 필드). 활성 편집을 이동 대입으로 덮어도 Cancel이다.
TEST(InteractiveEdit_RestoresReadOnlyAndMemoryValues) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make<EditTarget>(1);
    EditTarget* target = fixture.Get(a.Handle());
    REQUIRE(target->title.TryAssign("start"));
    REQUIRE(target->shownTitle.TryAssign("shown"));
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.titlePath.View(), EditChangeKind::Committed}};
    PropertyPathBuffer lockedPath;
    REQUIRE(fixture.Parse("locked", lockedPath));
    const EditItem both[] = {{lockedPath.View(), EditChangeKind::Committed},
                             {fixture.titlePath.View(), EditChangeKind::Committed}};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, both, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WriteLockedAndTitle, &fixture));
        CHECK(target->locked && target->title.View() == StringView("drag"));
        REQUIRE(edit.Cancel());
        CHECK(!target->locked);
        CHECK(target->title.View() == StringView("start"));
        CHECK(target->shownTitle.View() == StringView("shown"));
    }

    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    REQUIRE(edit.Update(&WriteLockedAndTitle, &fixture));
    CHECK(target->title.View() == StringView("drag"));
    edit = InteractiveEdit();
    CHECK(target->title.View() == StringView("start"));
    // locked는 이 편집의 항목이 아니라 되돌리지 않는다.
    CHECK(target->locked);
}

namespace {

// 적용 안에서 본 것이다(관찰자 OnUndoApplied).
struct UndoProbe {
    Fixture* fixture = nullptr;
    Span<const UndoTarget> targets{};
    bool applying = false;
    ErrorCode nested = ErrorCode::None;
    ErrorCode edit = ErrorCode::None;
    // 있으면 발행 중 그 관찰자를 뗀다(제거는 즉시 — 이번 발행의 뒤 관찰자도 받지 않는다).
    EditObserver* removeMe = nullptr;
};

void InsideUndo(void* user, const EditBatch&) noexcept {
    auto& probe = *static_cast<UndoProbe*>(user);
    Fixture& fixture = *probe.fixture;
    if (probe.removeMe) {
        fixture.observers.Remove(*probe.removeMe);
    }

    probe.applying = fixture.registry.IsApplyingUndo();
    probe.nested = ErrorOf(ApplyUndo(fixture.registry, fixture.access, probe.targets));
    const ObjectHandle objects[] = {probe.targets[0].object};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    LevelWrite write{fixture, 77};
    probe.edit = ErrorOf(EditObjects(fixture.registry, fixture.access,
                                     {objects, items, EditOrigin::User}, &WriteLevel, &write));
}

// OnUndoApplied 안에서 첫 대상의 previous(교환 뒤 상자 — 적용 전 값) level을 읽는다.
struct PreviousProbe {
    Fixture* fixture = nullptr;
    int64 level = -1;
};

void ReadPrevious(void* user, const EditBatch& batch) noexcept {
    auto& probe = *static_cast<PreviousProbe*>(user);
    if (batch.undo.IsEmpty() || batch.undo[0].previous.IsEmpty()) {
        return;
    }

    // 읽기만 한다(PathTarget::Value는 상자 대상 하나로 읽기·쓰기를 함께 받는다).
    auto& box = const_cast<DetachedValue&>(*batch.undo[0].previous[0]);
    FieldValue value(probe.fixture->allocator);
    if (PathRead(probe.fixture->registry, probe.fixture->access, PathTarget::Value(box),
                 probe.fixture->levelPath.View(), value)) {
        probe.level = value.signedInteger;
    }
}

} // namespace

// undo 기록·적용(CN-D28): 대상 둘(기반 — level·title·ReadOnly locked, 파생 — level, 파생은 기반의
// private AfterUndo를 물려받는다)의 기록을 적용하면 setter 없이 교환한다(ReadOnly 포함). 순서는
// 교환 → Apply(SyncLevel 한 번 — 모든 대상 교환 뒤라 peer의 되돌린 값을 본다) → AfterUndo(대상
// 순서, Apply 뒤 값·되쓴 필드·previous) → 관찰자 OnUndoApplied(origin Undo, previous는 적용 전 값)
// → 필드 통지(관찰자 뒤, 한 번)다. BeforeEdit·AfterEdit·CanEdit은 없다. 같은 기록을 다시 적용하면
// redo이고 한 번 더면 다시 undo다(넓은 대상 뒤 좁은 대상 — 준비 자리 재사용).
TEST(ApplyUndo_SwapsInOrderAndRedoes) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTargetChild>(2);
    EditTarget* first = fixture.Get(a.Handle());
    EditTarget* second = fixture.Get(b.Handle());
    REQUIRE(first && second);
    first->peerLevel = &second->level;
    REQUIRE(first->title.TryAssign("start"));
    PropertyPathBuffer lockedPath;
    REQUIRE(fixture.Parse("locked", lockedPath));
    const Guid locked = lockedPath.View().steps[0].fieldId;

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid firstFields[] = {fixture.level, fixture.title, locked};
    DetachedValue firstValues[] = {DetachedValue(objects), DetachedValue(objects),
                                   DetachedValue(objects)};
    DetachedValue* const firstBoxes[] = {&firstValues[0], &firstValues[1], &firstValues[2]};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), firstFields[index],
                                 firstValues[index]));
    }

    const Guid secondFields[] = {fixture.level};
    DetachedValue secondValue(objects);
    DetachedValue* const secondBoxes[] = {&secondValue};
    REQUIRE(
        CaptureUndoValue(fixture.registry, fixture.access, b.Handle(), fixture.level, secondValue));

    // 기록 뒤의 편집(직접 쓰기 — 기록 값과 다르게).
    first->level = 10;
    REQUIRE(first->title.TryAssign("edited"));
    first->locked = true;
    second->level = 20;
    const UndoTarget targets[] = {{a.Handle(), firstFields, firstBoxes},
                                  {b.Handle(), secondFields, secondBoxes}};

    uint32 notified = 0;
    usize observedWhenNotified = 0;
    auto subscribed = fixture.registry.TrySubscribe(
        fixture.access, a.Handle(), {fixture.level},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            ++notified;
            observedWhenNotified = recorder.Count(ObservedCall::Undo);
        }));
    REQUIRE(subscribed);
    PreviousProbe previous{&fixture};
    recorder.onUndo = &ReadPrevious;
    recorder.onUndoUser = &previous;
    fixture.log.Clear();
    const uint32 syncs = first->syncs;

    auto undone = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(undone);
    CHECK(undone.Value().written == 2 && undone.Value().failed == 0);
    CHECK(undone.Value().partial == 0 && undone.Value().firstError == ErrorCode::None);
    CHECK(first->level == 1 && first->title.View() == StringView("start") && !first->locked);
    CHECK(second->level == 2);
    CHECK(first->syncs == syncs + 1 && first->shownLevel == 1 && second->shownLevel == 2);
    // 앞 대상의 Apply가 뒤 대상의 되돌린 값을 본다(Apply는 모든 교환 뒤).
    CHECK(first->peerSeen == 2);
    CHECK(previous.level == 10);
    CHECK(!fixture.registry.IsApplyingUndo());

    REQUIRE(fixture.log.count == 2);
    const EditHookCall& firstUndo = fixture.log.calls[0];
    CHECK(firstUndo.hook == EditHookName::Undo && firstUndo.object == a.Handle());
    CHECK(firstUndo.levelSeen == 1 && firstUndo.shownSeen == 1);
    CHECK(firstUndo.undoFields == 3 && firstUndo.undoPrevious == 3);
    CHECK(firstUndo.memberField == fixture.level);
    const EditHookCall& secondUndo = fixture.log.calls[1];
    CHECK(secondUndo.hook == EditHookName::Undo && secondUndo.object == b.Handle());
    CHECK(secondUndo.levelSeen == 2 && secondUndo.shownSeen == 2 && secondUndo.undoFields == 1);

    REQUIRE(recorder.count == 1);
    const Observed& observed = recorder.calls[0];
    CHECK(observed.call == ObservedCall::Undo && observed.origin == EditOrigin::Undo);
    CHECK(observed.kind == EditChangeKind::General);
    CHECK(observed.objects == 2 && observed.items == 0 && observed.results == 2);
    CHECK(observed.undo == 2 && observed.undoFields[0] == 3 && observed.undoPrevious[0] == 3);
    CHECK(observed.undoFields[1] == 1);
    CHECK(observed.result[0].write == EditWriteState::Written && observed.result[0].changed);
    CHECK(observed.result[1].object == b.Handle());
    CHECK(notified == 1 && observedWhenNotified == 1);

    // 같은 기록 재적용 = redo, 한 번 더 = undo(상자는 매번 같은 필드의 상자로 남는다).
    auto redone = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(redone);
    CHECK(redone.Value().written == 2);
    CHECK(first->level == 10 && first->title.View() == StringView("edited") && first->locked);
    CHECK(second->level == 20 && first->shownLevel == 10 && first->peerSeen == 20);
    CHECK(previous.level == 1);
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(first->level == 1 && first->title.View() == StringView("start") && !first->locked);
    CHECK(second->level == 2);
    CHECK(fixture.log.Count(EditHookName::Before) == 0);
    CHECK(fixture.log.Count(EditHookName::After) == 0);
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 0);
    CHECK(notified == 3);
}

// 컨테이너·Optional·heap 상자(정적 배열 — 인라인 64B보다 크다) 필드도 undo → redo → undo로 교환된다
// (값은 객체 allocator째 오간다).
TEST(ApplyUndo_ContainerFieldsRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto created =
        fixture.registry.NewObject<NotifyWidget>(fixture.access, TypeIdOf<NotifyWidget>(), {}, {});
    REQUIRE(created);
    const ObjectHandle object = created.Value().Handle();
    auto borrowed = fixture.registry.Resolve<NotifyWidget>(fixture.access, object);
    REQUIRE(borrowed);
    auto resolved = borrowed.Value().Get();
    REQUIRE(resolved);
    NotifyWidget* widget = resolved.Value();
    REQUIRE(widget->values.TryPushBack(1));
    REQUIRE(widget->values.TryPushBack(2));
    REQUIRE(widget->scores.Insert(1, 10));
    widget->grid[GridLast] = 5;
    // 생성자가 maybeSpan을 set으로 둔다(high 3), nickname은 unset이다.

    const TypeId type = TypeIdOf<NotifyWidget>();
    const Guid fields[] = {
        IdOf(fixture.types, type, "values"), IdOf(fixture.types, type, "nickname"),
        IdOf(fixture.types, type, "scores"), IdOf(fixture.types, type, "maybeSpan"),
        IdOf(fixture.types, type, "grid")};
    Allocator& objects = fixture.registry.ObjectAllocator();
    DetachedValue values[] = {DetachedValue(objects), DetachedValue(objects),
                              DetachedValue(objects), DetachedValue(objects),
                              DetachedValue(objects)};
    DetachedValue* const boxes[] = {&values[0], &values[1], &values[2], &values[3], &values[4]};
    for (usize index = 0; index < 5; ++index) {
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, object, fields[index],
                                 values[index]));
    }

    REQUIRE(widget->values.TryPushBack(3));
    REQUIRE(widget->nickname.Emplace(objects).TryAssign("nick"));
    REQUIRE(widget->scores.Insert(2, 20));
    widget->maybeSpan.Reset();
    widget->grid[GridLast] = 9;
    const UndoTarget targets[] = {{object, fields, boxes}};

    const auto checkStart = [&]() noexcept {
        CHECK(widget->values.Size() == 2 && widget->values[1] == 2);
        CHECK(!widget->nickname.HasValue());
        CHECK(widget->scores.Contains(1) && !widget->scores.Contains(2));
        CHECK(widget->maybeSpan.HasValue() && widget->maybeSpan.Value().high == 3);
        CHECK(widget->grid[GridLast] == 5);
    };
    const auto checkEdited = [&]() noexcept {
        CHECK(widget->values.Size() == 3 && widget->values[2] == 3);
        CHECK(widget->nickname.HasValue() && widget->nickname.Value().View() == StringView("nick"));
        CHECK(widget->scores.Contains(2));
        CHECK(!widget->maybeSpan.HasValue());
        CHECK(widget->grid[GridLast] == 9);
    };
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    checkStart();
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    checkEdited();
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    checkStart();
}

// 대상 하나의 되쓰기는 원자다: 둘째 필드 준비가 실패한 대상(다른 필드의 상자)은 첫 필드도 바꾸지
// 않고, Discard된 대상은 StaleHandle로 건너뛴다. 나머지 대상은 되쓰고 AfterUndo·관찰자 결과는
// 객체별 이다(실패한 대상은 AfterUndo가 없고 undo 필드가 비어 있다).
TEST(ApplyUndo_PerTargetFailureIsAtomic) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    auto c = fixture.Make<EditTarget>(3);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid levelOnly[] = {fixture.level};
    const Guid levelAndTitle[] = {fixture.level, fixture.title};
    DetachedValue aValue(objects);
    DetachedValue bLevel(objects);
    DetachedValue bWrong(objects);
    DetachedValue cValue(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level, aValue));
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, b.Handle(), fixture.level, bLevel));
    // title 자리에 level 상자 — 준비가 거부한다.
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, b.Handle(), fixture.level, bWrong));
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, c.Handle(), fixture.level, cValue));
    fixture.Get(a.Handle())->level = 11;
    fixture.Get(b.Handle())->level = 12;
    const ObjectHandle discarded = c.Handle();
    REQUIRE(fixture.registry.Discard(fixture.access, discarded));
    DetachedValue* const aBoxes[] = {&aValue};
    DetachedValue* const bBoxes[] = {&bLevel, &bWrong};
    DetachedValue* const cBoxes[] = {&cValue};
    const UndoTarget targets[] = {{a.Handle(), levelOnly, aBoxes},
                                  {b.Handle(), levelAndTitle, bBoxes},
                                  {discarded, levelOnly, cBoxes}};
    fixture.log.Clear();
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 2);
    CHECK(applied.Value().partial == 0 && applied.Value().firstError != ErrorCode::None);
    CHECK(fixture.Get(a.Handle())->level == 1);
    CHECK(fixture.Get(b.Handle())->level == 12);
    REQUIRE(fixture.log.count == 1);
    CHECK(fixture.log.calls[0].object == a.Handle());
    REQUIRE(recorder.count == 1);
    const Observed& observed = recorder.calls[0];
    CHECK(observed.results == 3 && observed.undo == 3);
    CHECK(observed.result[0].write == EditWriteState::Written);
    CHECK(observed.result[1].write == EditWriteState::NotWritten);
    CHECK(observed.result[1].result != ErrorCode::None);
    CHECK(observed.result[2].write == EditWriteState::NotWritten);
    CHECK(observed.result[2].result == ErrorCode::StaleHandle ||
          observed.result[2].result == ErrorCode::Destroyed);
    CHECK(observed.undoFields[0] == 1 && observed.undoFields[1] == 0 &&
          observed.undoFields[2] == 0);

    // 실패한 대상의 상자는 기록 값 그대로다 — 고친 기록으로 다시 적용하면 된다.
    DetachedValue* const retryBoxes[] = {&bLevel};
    const UndoTarget retry[] = {{b.Handle(), levelOnly, retryBoxes}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, retry));
    CHECK(fixture.Get(b.Handle())->level == 2);
}

// 인자·문맥 거부는 아무것도 쓰지 않는다: 빈 targets·빈 fields·길이 다름·한 대상 안의 같은 필드·같은
// 객체가 두 대상 InvalidArgument, 진행 중 Interactive Busy. 기록: 비어 있지 않은 상자(앞 기록 —
// 그대로 둔다)·다른 allocator 상자 InvalidArgument, 강한 참조 필드 Unsupported(상자는 빈 채),
// Discard된 객체 오류.
TEST(ApplyUndo_RejectsInvalidTargetsAndCaptures) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    auto b = fixture.Make<EditTarget>(2);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid level[] = {fixture.level};
    const Guid twice[] = {fixture.level, fixture.level};
    DetachedValue first(objects);
    DetachedValue second(objects);
    DetachedValue other(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level, first));
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level, second));
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, b.Handle(), fixture.level, other));
    fixture.Get(a.Handle())->level = 9;
    fixture.Get(b.Handle())->level = 8;
    DetachedValue* const both[] = {&first, &second};
    DetachedValue* const firstOnly[] = {&first};
    DetachedValue* const secondOnly[] = {&second};
    DetachedValue* const otherOnly[] = {&other};

    const auto rejected = [&](Span<const UndoTarget> targets) noexcept {
        return ErrorOf(ApplyUndo(fixture.registry, fixture.access, targets));
    };
    CHECK(rejected({}) == ErrorCode::InvalidArgument);
    const UndoTarget noFields[] = {{a.Handle(), {}, {}}};
    CHECK(rejected(noFields) == ErrorCode::InvalidArgument);
    const UndoTarget mismatch[] = {{a.Handle(), level, both}};
    CHECK(rejected(mismatch) == ErrorCode::InvalidArgument);
    const UndoTarget sameField[] = {{a.Handle(), twice, both}};
    CHECK(rejected(sameField) == ErrorCode::InvalidArgument);
    // 앞 대상은 유효하지만 같은 객체가 두 번이다 — 앞 대상도 쓰지 않는다.
    const UndoTarget sameObject[] = {{a.Handle(), level, firstOnly},
                                     {b.Handle(), level, otherOnly},
                                     {a.Handle(), level, secondOnly}};
    CHECK(rejected(sameObject) == ErrorCode::InvalidArgument);
    CHECK(fixture.Get(a.Handle())->level == 9 && fixture.Get(b.Handle())->level == 8);

    const ObjectHandle editing[] = {b.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {editing, items, EditOrigin::User});
        REQUIRE(begun);
        const UndoTarget valid[] = {{a.Handle(), level, firstOnly}};
        CHECK(rejected(valid) == ErrorCode::Busy);
        REQUIRE(begun.Value().Cancel());
    }

    CHECK(fixture.Get(a.Handle())->level == 9);
    CHECK(recorder.Count(ObservedCall::Undo) == 0);

    // 비어 있지 않은 상자에 다시 기록하면 거부하고 앞 기록(level 1)을 지킨다.
    CHECK(ErrorOf(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level,
                                   first)) == ErrorCode::InvalidArgument);
    const UndoTarget kept[] = {{a.Handle(), level, firstOnly}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, kept));
    CHECK(fixture.Get(a.Handle())->level == 1);

    SystemAllocator foreign;
    DetachedValue foreignBox(foreign);
    CHECK(ErrorOf(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level,
                                   foreignBox)) == ErrorCode::InvalidArgument);
    DetachedValue partnerBox(objects);
    CHECK(ErrorOf(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.partner,
                                   partnerBox)) == ErrorCode::Unsupported);
    CHECK(partnerBox.IsEmpty());
    auto c = fixture.Make<EditTarget>(3);
    const ObjectHandle gone = c.Handle();
    REQUIRE(fixture.registry.Discard(fixture.access, gone));
    DetachedValue goneBox(objects);
    CHECK(!CaptureUndoValue(fixture.registry, fixture.access, gone, fixture.level, goneBox));
    CHECK(goneBox.IsEmpty());
}

// 적용 중: IsApplyingUndo가 참이고(필드 통지까지), 관찰자 안의 중첩 ApplyUndo는 Busy, 일반 편집은
// 된다(재진입 허용 — 그 편집의 Before·After도 정상). 발행 중 뗀 관찰자는 이번 발행을 받지 않는다.
// 기록은 진행 중 Interactive의 관찰자 Before 안에서도 된다(Transaction이 기록하는 자리).
TEST(ApplyUndo_ReentrancyAndCaptureDuringEdit) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    Recorder removed;
    REQUIRE(fixture.observers.Add(recorder));
    REQUIRE(fixture.observers.Add(removed));
    auto a = fixture.Make<EditTarget>(1);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid level[] = {fixture.level};
    DetachedValue value(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, a.Handle(), fixture.level, value));
    fixture.Get(a.Handle())->level = 5;
    DetachedValue* const boxes[] = {&value};
    const UndoTarget targets[] = {{a.Handle(), level, boxes}};
    UndoProbe probe{&fixture, targets};
    probe.removeMe = &removed;
    recorder.onUndo = &InsideUndo;
    recorder.onUndoUser = &probe;
    bool applyingWhenNotified = false;
    auto subscribed = fixture.registry.TrySubscribe(
        fixture.access, a.Handle(), {fixture.level},
        FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
            applyingWhenNotified = applyingWhenNotified || fixture.registry.IsApplyingUndo();
        }));
    REQUIRE(subscribed);
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(probe.applying && probe.nested == ErrorCode::Busy && probe.edit == ErrorCode::None);
    // 관찰자 안의 편집이 마지막 쓰기다.
    CHECK(fixture.Get(a.Handle())->level == 77);
    CHECK(applyingWhenNotified && !fixture.registry.IsApplyingUndo());
    CHECK(recorder.Count(ObservedCall::Before) == 1 && recorder.Count(ObservedCall::After) == 1);
    CHECK(removed.Count(ObservedCall::Undo) == 0);
    recorder.onUndo = nullptr;

    // 진행 중 Interactive의 관찰자 Before 안의 기록.
    struct Capture {
        Fixture* fixture = nullptr;
        ObjectHandle object{};
        DetachedValue* box = nullptr;
        ErrorCode result = ErrorCode::Unsupported;
    };
    DetachedValue captured(objects);
    Capture capture{&fixture, a.Handle(), &captured};
    recorder.onBefore = [](void* user) noexcept {
        auto& state = *static_cast<Capture*>(user);
        state.result = ErrorOf(CaptureUndoValue(state.fixture->registry, state.fixture->access,
                                                state.object, state.fixture->level, *state.box));
    };
    recorder.onBeforeUser = &capture;
    const ObjectHandle editing[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {editing, items, EditOrigin::User});
    REQUIRE(begun);
    CHECK(capture.result == ErrorCode::None && !captured.IsEmpty());
    LevelWrite write{fixture, 40};
    REQUIRE(begun.Value().Commit(&WriteLevel, &write));
    CHECK(fixture.Get(a.Handle())->level == 40);
    // 그 기록으로 undo하면 Begin 전 값이다.
    DetachedValue* const recorded[] = {&captured};
    const UndoTarget undo[] = {{a.Handle(), level, recorded}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, undo));
    CHECK(fixture.Get(a.Handle())->level == 77);
}

// log에서 마지막 CanEdit 질문의 출처다(질문이 없으면 Undo — CanEdit은 Undo로 묻지 않는다).
EditOrigin LastCanEditOrigin(const EditHookLog& log) noexcept {
    EditOrigin origin = EditOrigin::Undo;
    for (usize index = 0; index < log.count; ++index) {
        if (log.calls[index].hook == EditHookName::CanEdit) {
            origin = log.calls[index].origin;
        }
    }

    return origin;
}

// EQ1(Docs/Design/RocksStrata 40.11절, CN-D17 개정 22): CanEdit 질문은 편집 출처를 싣는다 — 편집
// 진입점(EditObjects·EditField·InteractiveEdit::Begin)은 요청 출처, CanEditTargets는 기본 User·인자
// 출처. 출처로 잠그는 형(지형 region처럼)은 사용자·도구 편집을 거부하고 전파는 받는다.
TEST(EditObjects_CanEditQuestionCarriesOrigin) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make<EditTarget>(1);
    fixture.Get(a.Handle())->lockSourcedEdits = true;
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};

    LevelWrite write{fixture, 4};
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                              &WriteLevel, &write)) == ErrorCode::Unsupported);
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 1);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::User);
    CHECK(ErrorOf(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::Tool},
                              &WriteLevel, &write)) == ErrorCode::Unsupported);
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 2);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::Tool);
    CHECK(write.calls == 0 && fixture.Get(a.Handle())->level == 1);
    auto propagated = EditObjects(fixture.registry, fixture.access,
                                  {objects, items, EditOrigin::Propagation}, &WriteLevel, &write);
    REQUIRE(propagated);
    CHECK(propagated.Value().written == 1 && fixture.Get(a.Handle())->level == 4);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::Propagation);

    fixture.log.Clear();
    const FieldValue nine = fixture.Int(9);
    CHECK(ErrorOf(EditField(fixture.registry, fixture.access, objects, fixture.levelPath.View(),
                            nine, EditChangeKind::Committed, EditOrigin::User)) ==
          ErrorCode::Unsupported);
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 1);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::User);
    auto fielded = EditField(fixture.registry, fixture.access, objects, fixture.levelPath.View(),
                             nine, EditChangeKind::Committed, EditOrigin::Propagation);
    REQUIRE(fielded);
    CHECK(fixture.Get(a.Handle())->level == 9);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::Propagation);

    fixture.log.Clear();
    CHECK(ErrorOf(InteractiveEdit::Begin(fixture.registry, fixture.access,
                                         {objects, items, EditOrigin::User})) ==
          ErrorCode::Unsupported);
    CHECK(fixture.log.Count(EditHookName::CanEdit) == 1);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::User);
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::Propagation});
    REQUIRE(begun);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::Propagation);
    write.value = 11;
    REQUIRE(begun.Value().Commit(&WriteLevel, &write));
    CHECK(fixture.Get(a.Handle())->level == 11);

    fixture.log.Clear();
    auto refused =
        CanEditTargets(fixture.registry, fixture.access, objects, fixture.levelPath.View());
    REQUIRE(refused);
    CHECK(refused.Value() == 0 && fixture.log.Count(EditHookName::CanEdit) == 1);
    CHECK(LastCanEditOrigin(fixture.log) == EditOrigin::User);
    refused = CanEditTargets(fixture.registry, fixture.access, objects, fixture.levelPath.View(),
                             EditOrigin::Propagation);
    REQUIRE(refused);
    CHECK(refused.Value() == NoTargetIndex &&
          LastCanEditOrigin(fixture.log) == EditOrigin::Propagation);
    CHECK(!fixture.log.overflow);
}

} // namespace edit_objects_tests_file

#endif
