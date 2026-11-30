#include <ReflectionTestFixtures/EditFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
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
// 없는 되쓰기·끝내지 않은 소멸·강한 참조 Unsupported·Discard된 객체 건너뛰기·진행 중 다른 편집
// Busy).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::EditHider;
using reflection_fixture::EditHookCall;
using reflection_fixture::EditHookLog;
using reflection_fixture::EditHookName;
using reflection_fixture::EditTarget;
using reflection_fixture::EditTargetChild;

namespace edit_objects_tests_file {

namespace {

constexpr usize MaxObserved = 16;
constexpr usize MaxObservedObjects = 4;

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
    Cancelled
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
};

// 관찰자다. onBefore가 있으면 OnBeforeEdit 안에서 부른다(발행 중 추가·제거).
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
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        Push(ObservedCall::Cancelled, batch);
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
            !GeneratedType<EditHider>::Register(types)) {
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

// Begin 실패: 강한 참조 필드는 시작 값을 둘 수 없어 Unsupported, 모두 같은 값이면 InvalidArgument —
// 관찰자·BeforeEdit 없이 끝나고 Registry는 Busy가 아니다.
TEST(InteractiveEdit_BeginRejections) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Recorder recorder;
    REQUIRE(fixture.observers.Add(recorder));
    auto a = fixture.Make<EditTarget>(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem strong[] = {{fixture.partnerPath.View(), EditChangeKind::Committed}};
    CHECK(ErrorOf(InteractiveEdit::Begin(fixture.registry, fixture.access,
                                         {objects, strong, EditOrigin::User})) ==
          ErrorCode::Unsupported);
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

} // namespace edit_objects_tests_file

#endif
