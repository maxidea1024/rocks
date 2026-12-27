#include <Base/Compiler.h>
#include <ReflectionTestFixtures/EditCompanionFixture.generated.h>
#include <ReflectionTestFixtures/EditFixture.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 동반 필드 시험이다(Docs/Design/ChangeNotification.ko.md CN-D31, Docs/Design/RocksStrata/
// 40-PeerRequests.ko.md 40.9절 EF1): Before·After batch의 companions(객체 순번·필드), origin
// Propagation은 없음, 중복·항목 필드 빼기, hook 오류와 형의 필드가 아닌 ID는 편집 실패(관찰자·쓰기
// 없음·Error 로그), 파생이 기반 private hook을 물려받음, Interactive는 Begin에서 한 번 모으고
// Cancel이 동반 필드를 시작 값으로 되쓴다, 강한 참조 동반 필드는 Begin Unsupported.
using namespace rocks;
namespace edit_companion_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

using reflection_fixture::EditCompanionChild;
using reflection_fixture::EditCompanionTarget;
using reflection_fixture::EditTarget;

constexpr usize MaxCompanionBatches = 8;
constexpr usize MaxCompanionsSeen = 4;

class CompanionLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors +=
            event.category == StringView("Object.Edit") && event.level == LogLevel::Error ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

enum class CompanionCall : uint8 {
    Before,
    After,
    Cancelled
};

// 관찰자 발행 하나의 동반 필드 기록이다(앞 MaxCompanionsSeen개).
struct CompanionBatch {
    CompanionCall call = CompanionCall::Before;
    uint64 serial = 0;
    usize count = 0;
    EditCompanion companions[MaxCompanionsSeen] = {};
};

class CompanionRecorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        Push(CompanionCall::Before, batch);
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        Push(CompanionCall::After, batch);
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        Push(CompanionCall::Cancelled, batch);
    }

    CompanionBatch batches[MaxCompanionBatches] = {};
    usize count = 0;

private:
    void Push(CompanionCall call, const EditBatch& batch) noexcept {
        if (count == MaxCompanionBatches) {
            return;
        }

        CompanionBatch& seen = batches[count++];
        seen.call = call;
        seen.serial = batch.serial;
        seen.count = batch.companions.Size();
        for (usize index = 0; index < batch.companions.Size() && index < MaxCompanionsSeen;
             ++index) {
            seen.companions[index] = batch.companions[index];
        }
    }
};

Guid FieldIdOf(TypeRegistry& types, TypeId type, const char* name) noexcept {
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

template <class T>
ErrorCode CompanionErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 시험 하나의 문맥이다: 로그 sink, 타입 등록, 관찰자, 경로.
struct CompanionFixture {
    explicit CompanionFixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), logs(logAllocator, LogConfig()), types(allocator_),
          registry(allocator_, types, {0x45434d50, 1}), observers(allocator_) {
    }

    ~CompanionFixture() {
        registry.SetEditObservers(nullptr);
    }

    static LogSystemConfig LogConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    bool Start() noexcept {
        if (!logs.AddSink(sink) || !logs.Start()) {
            return false;
        }

        if (!GeneratedType<EditTarget>::Register(types) ||
            !GeneratedType<EditCompanionTarget>::Register(types) ||
            !GeneratedType<EditCompanionChild>::Register(types)) {
            return false;
        }

        const TypeId type = TypeIdOf<EditCompanionTarget>();
        value = FieldIdOf(types, type, "value");
        marker = FieldIdOf(types, type, "marker");
        partner = FieldIdOf(types, type, "partner");
        foreign = FieldIdOf(types, TypeIdOf<EditTarget>(), "level");
        registry.SetEditObservers(&observers);
        auto lease = types.Acquire(type);
        return lease && ParsePropertyPath(lease.Value(), StringView("value"), valuePath) &&
               ParsePropertyPath(lease.Value(), StringView("marker"), markerPath) &&
               observers.Add(recorder);
    }

    // value를 바꾸면 companion을 알리는 T를 만든다.
    template <class T>
    RootRef<T> Make(Guid companion) noexcept {
        auto created = registry.NewObject<T>(access, TypeIdOf<T>(), {}, {});
        if (!created) {
            return RootRef<T>();
        }

        if (EditCompanionTarget* target = Get(created.Value().Handle())) {
            target->watched = value;
            target->companion = companion;
            target->collects = &collects;
        }

        return Move(created.Value());
    }

    EditCompanionTarget* Get(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<EditCompanionTarget>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    FieldValue Int(int64 number) noexcept {
        FieldValue out(allocator);
        out.kind = ValueKind::Int32;
        out.signedInteger = number;
        return out;
    }

    Result<EditOutcome> SetValue(Span<const ObjectHandle> objects, int64 number,
                                 EditOrigin origin = EditOrigin::User) noexcept {
        return EditField(registry, access, objects, valuePath.View(), Int(number),
                         EditChangeKind::Committed, origin);
    }

    uint32 Errors() noexcept {
        logs.Pump();
        return sink.errors;
    }

    SystemAllocator& allocator;
    SystemAllocator logAllocator;
    CompanionLogSink sink;
    LogSystem logs;
    LogInstallScope installed{logs};
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    EditObservers observers;
    CompanionRecorder recorder;
    uint32 collects = 0;
    Guid value{};
    Guid marker{};
    Guid partner{};
    Guid foreign{};
    PropertyPathBuffer valuePath;
    PropertyPathBuffer markerPath;
};

// 쓰기 콜백 문맥이다: value를 number로 경로 쓰기한다.
struct CompanionWrite {
    CompanionFixture& fixture;
    int64 number = 0;
};

EditWrite WriteCompanionValue(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<CompanionWrite*>(user);
    const FieldValue number = write.fixture.Int(write.number);
    if (auto written = PathWrite(write.fixture.registry, write.fixture.access, object,
                                 write.fixture.valuePath.View(), number);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

} // namespace

// 같은 형 두 객체의 value 편집: Before·After batch가 같은 companions(객체 순번마다 marker 하나 —
// 두 번 알려도 하나), AfterEdit가 marker를 올린다. hook은 객체·항목마다 한 번이다.
TEST(EditCompanions_BatchesCarryCompanions) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto second = fixture.Make<EditCompanionTarget>(fixture.marker);
    REQUIRE(!first.Handle().IsNull() && !second.Handle().IsNull());
    const ObjectHandle objects[] = {first.Handle(), second.Handle()};
    auto edited = fixture.SetValue(objects, 7);
    REQUIRE(edited);
    CHECK(edited.Value().written == 2);
    CHECK(fixture.collects == 2);
    CHECK(fixture.Get(objects[0])->value == 7 && fixture.Get(objects[0])->marker == 1);
    CHECK(fixture.Get(objects[1])->marker == 1);
    const CompanionRecorder& recorder = fixture.recorder;
    REQUIRE(recorder.count == 2);
    CHECK(recorder.batches[0].call == CompanionCall::Before);
    CHECK(recorder.batches[1].call == CompanionCall::After);
    for (usize index = 0; index < 2; ++index) {
        const CompanionBatch& batch = recorder.batches[index];
        REQUIRE(batch.count == 2);
        CHECK(batch.companions[0].objectIndex == 0 && batch.companions[0].field == fixture.marker);
        CHECK(batch.companions[1].objectIndex == 1 && batch.companions[1].field == fixture.marker);
    }

    CHECK(fixture.Errors() == 0);
}

// origin Propagation(원형 전파)은 hook이 거르므로 companions가 없고 marker도 그대로다. 같은 값으로
// 빠진 객체는 모으지 않는다(objectIndex는 남은 객체의 순번이다 — 요청 색인 1이 0이 된다).
TEST(EditCompanions_OriginAndUnchangedObjects) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto second = fixture.Make<EditCompanionTarget>(fixture.marker);
    const ObjectHandle objects[] = {first.Handle(), second.Handle()};
    REQUIRE(fixture.SetValue(objects, 3, EditOrigin::Propagation));
    CHECK(fixture.Get(objects[0])->marker == 0);
    REQUIRE(fixture.recorder.count == 2);
    CHECK(fixture.recorder.batches[0].count == 0 && fixture.recorder.batches[1].count == 0);

    fixture.recorder.count = 0;
    fixture.Get(objects[0])->value = 9;
    REQUIRE(fixture.SetValue(objects, 9, EditOrigin::Tool));
    REQUIRE(fixture.recorder.count == 2);
    REQUIRE(fixture.recorder.batches[0].count == 1);
    CHECK(fixture.recorder.batches[0].companions[0].objectIndex == 0);
    CHECK(fixture.Get(objects[0])->marker == 0 && fixture.Get(objects[1])->marker == 1);
}

// 편집 항목의 최상위 필드를 알리면 빠진다(이미 기록된다): value가 value를 알리면 빈 목록, 항목이
// value·marker 둘이면 marker도 빠진다.
TEST(EditCompanions_ItemFieldsAreNotCompanions) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto self = fixture.Make<EditCompanionTarget>(fixture.value);
    const ObjectHandle selfObjects[] = {self.Handle()};
    REQUIRE(fixture.SetValue(selfObjects, 4));
    REQUIRE(fixture.recorder.count == 2);
    CHECK(fixture.recorder.batches[0].count == 0);

    fixture.recorder.count = 0;
    auto both = fixture.Make<EditCompanionTarget>(fixture.marker);
    const ObjectHandle objects[] = {both.Handle()};
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed},
                              {fixture.markerPath.View(), EditChangeKind::Committed}};
    CompanionWrite write{fixture, 5};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteCompanionValue, &write));
    REQUIRE(fixture.recorder.count == 2);
    CHECK(fixture.recorder.batches[0].count == 0 && fixture.recorder.batches[1].count == 0);
}

// hook 오류는 편집 실패다: 그 오류, Error 로그, 관찰자 발행·쓰기·AfterEdit 없음. 형의 필드가 아닌
// ID(다른 형의 필드)는 InvalidArgument다 — 둘째 객체만 잘못이어도 첫 객체를 쓰지 않는다.
TEST(EditCompanions_FailuresStopTheEdit) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto failing = fixture.Make<EditCompanionTarget>(fixture.marker);
    fixture.Get(failing.Handle())->fail = ErrorCode::OutOfMemory;
    const ObjectHandle failingObjects[] = {failing.Handle()};
    CHECK(CompanionErrorOf(fixture.SetValue(failingObjects, 6)) == ErrorCode::OutOfMemory);
    CHECK(fixture.Get(failingObjects[0])->value == 0 &&
          fixture.Get(failingObjects[0])->marker == 0);
    CHECK(fixture.recorder.count == 0);
    CHECK(fixture.Errors() == 1);

    auto good = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto foreign = fixture.Make<EditCompanionTarget>(fixture.foreign);
    const ObjectHandle objects[] = {good.Handle(), foreign.Handle()};
    CHECK(CompanionErrorOf(fixture.SetValue(objects, 6)) == ErrorCode::InvalidArgument);
    CHECK(fixture.Get(objects[0])->value == 0 && fixture.Get(objects[0])->marker == 0);
    CHECK(fixture.recorder.count == 0);
    CHECK(fixture.Errors() == 2);
}

// 파생은 기반의 private hook을 등록에서 물려받는다.
TEST(EditCompanions_DerivedTypeInheritsHook) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto child = fixture.Make<EditCompanionChild>(fixture.marker);
    const ObjectHandle objects[] = {child.Handle()};
    REQUIRE(fixture.SetValue(objects, 2));
    CHECK(fixture.collects == 1);
    REQUIRE(fixture.recorder.count == 2);
    REQUIRE(fixture.recorder.batches[0].count == 1);
    CHECK(fixture.recorder.batches[0].companions[0].field == fixture.marker);
    CHECK(fixture.Get(objects[0])->marker == 1);
}

// Interactive: Begin이 한 번 모으고(갱신·Commit은 다시 모으지 않는다) 모든 batch가 같은 목록이다.
// Cancel은 value와 함께 marker를 시작 값으로 되쓴다(AfterEdit가 갱신마다 올린 값이 사라진다).
TEST(EditCompanions_InteractiveKeepsAndRestoresCompanions) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make<EditCompanionTarget>(fixture.marker);
    const ObjectHandle objects[] = {target.Handle()};
    fixture.Get(objects[0])->marker = 10;
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    CompanionWrite write{fixture, 1};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WriteCompanionValue, &write));
        write.number = 2;
        REQUIRE(edit.Update(&WriteCompanionValue, &write));
        CHECK(fixture.Get(objects[0])->marker == 12);
        CHECK(fixture.collects == 1);
        REQUIRE(edit.Cancel());
        CHECK(fixture.Get(objects[0])->value == 0 && fixture.Get(objects[0])->marker == 10);
    }

    const CompanionRecorder& recorder = fixture.recorder;
    REQUIRE(recorder.count == 4);
    CHECK(recorder.batches[3].call == CompanionCall::Cancelled);
    for (usize index = 0; index < recorder.count; ++index) {
        CHECK(recorder.batches[index].serial == recorder.batches[0].serial);
        REQUIRE(recorder.batches[index].count == 1);
        CHECK(recorder.batches[index].companions[0].field == fixture.marker);
    }

    // Commit은 남긴다.
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    write.number = 3;
    REQUIRE(edit.Commit(&WriteCompanionValue, &write));
    CHECK(fixture.Get(objects[0])->value == 3 && fixture.Get(objects[0])->marker == 11);
    CHECK(fixture.collects == 2);
}

// 객체마다 상자 폭이 다른 다중 객체 Interactive: 객체 0은 동반 필드가 없고(watched가 다른 필드)
// 객체 1·2는 marker다. Cancel이 세 객체의 value와 객체 1·2의 marker를 각자 시작 값으로 되쓴다.
TEST(EditCompanions_InteractiveCancelWithUnevenBoxes) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto plain = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto first = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto second = fixture.Make<EditCompanionChild>(fixture.marker);
    const ObjectHandle objects[] = {plain.Handle(), first.Handle(), second.Handle()};
    fixture.Get(objects[0])->watched = fixture.marker;
    const int32 startMarkers[] = {5, 6, 7};
    for (usize index = 0; index < 3; ++index) {
        fixture.Get(objects[index])->marker = startMarkers[index];
        fixture.Get(objects[index])->value = static_cast<int32>(index) + 1;
    }

    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    CompanionWrite write{fixture, 20};
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(fixture.recorder.count == 1);
        REQUIRE(fixture.recorder.batches[0].count == 2);
        CHECK(fixture.recorder.batches[0].companions[0].objectIndex == 1);
        CHECK(fixture.recorder.batches[0].companions[1].objectIndex == 2);
        REQUIRE(edit.Update(&WriteCompanionValue, &write));
        CHECK(fixture.Get(objects[0])->marker == 5 && fixture.Get(objects[1])->marker == 7);
        CHECK(fixture.Get(objects[2])->marker == 8 && fixture.Get(objects[2])->value == 20);
        REQUIRE(edit.Cancel());
    }

    for (usize index = 0; index < 3; ++index) {
        CHECK(fixture.Get(objects[index])->value == static_cast<int32>(index) + 1);
        CHECK(fixture.Get(objects[index])->marker == startMarkers[index]);
    }
}

// 강한 참조 동반 필드도 Interactive 시작 값에 들어간다: 끄는 동안 바뀐 partner를 Cancel이 시작
// 대상으로 되돌린다(value와 한 묶음).
TEST(EditCompanions_StrongReferenceCompanionInInteractive) {
    SystemAllocator allocator;
    CompanionFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make<EditCompanionTarget>(fixture.partner);
    auto start = fixture.Make<EditCompanionTarget>(fixture.marker);
    auto other = fixture.Make<EditCompanionTarget>(fixture.marker);
    const ObjectHandle objects[] = {target.Handle()};
    EditCompanionTarget* edited = fixture.Get(objects[0]);
    edited->value = 3;
    REQUIRE(
        fixture.registry.SetReference(fixture.access, objects[0], edited->partner, start.Handle()));
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    CompanionWrite write{fixture, 20};
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    InteractiveEdit edit = Move(begun.Value());
    REQUIRE(edit.Update(&WriteCompanionValue, &write));
    REQUIRE(
        fixture.registry.SetReference(fixture.access, objects[0], edited->partner, other.Handle()));
    REQUIRE(edit.Cancel());
    CHECK(edited->value == 3);
    CHECK(edited->partner.Handle() == start.Handle());
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.Errors() == 0);
}
#endif

} // namespace edit_companion_tests_file
