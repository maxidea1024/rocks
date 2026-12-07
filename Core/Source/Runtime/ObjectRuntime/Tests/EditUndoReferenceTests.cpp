#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// undo 참조 기록 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a): 강한
// 참조 최상위 필드(ObjectRef — ReadOnly 포함, ObjectRefArray, ObjectRefMap)의 기록·적용(undo →
// redo → undo), 받지 않는 모양(정적 배열·StructRefArray·값 필드)과 기록 인자 거부, 대상 하나의 원자
// 실패(죽은 대상 — 객체와 기록이 그대로, 값 자리와 함께), 참조만 있는 대상, 두 목록에 걸친 같은
// 필드.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignTarget;

namespace edit_undo_reference_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// OnUndoApplied의 대상마다 참조 필드 수를 받는다.
class UndoWatcher final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        ++calls;
        events = batch.undo.Size();
        if (events != 0) {
            firstReferences = batch.undo[0].referenceFields.Size();
            firstValues = batch.undo[0].fields.Size();
        }
    }

    uint32 calls = 0;
    usize events = 0;
    usize firstReferences = 0;
    usize firstValues = 0;
};

// 모듈 타입 등록, AssignHolder 하나와 AssignTarget 셋, 필드 ID다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x55524546, 1}), access(registry.OwnerAccess()),
          observers(allocator_) {
    }

    ~Fixture() {
        registry.SetEditObservers(nullptr);
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = registry.NewObject<AssignHolder>(access, TypeIdOf<AssignHolder>(), {}, {});
        if (!made) {
            return false;
        }

        holderRoot = Move(made.Value());
        holder = holderRoot.Handle();
        for (usize index = 0; index < TargetCount; ++index) {
            auto target =
                registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
            if (!target) {
                return false;
            }

            targetRoots[index] = Move(target.Value());
            targets[index] = targetRoots[index].Handle();
        }

        next = Id("next");
        anchorLink = Id("anchorLink");
        group = Id("group");
        named = Id("named");
        count = Id("count");
        registry.SetEditObservers(&observers);
        return !(next == Guid{}) && !(anchorLink == Guid{}) && !(group == Guid{}) &&
               !(named == Guid{}) && !(count == Guid{});
    }

    Guid Id(const char* name) noexcept {
        for (const FieldSchema& field : GeneratedType<AssignHolder>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
                return field.id;
            }
        }

        return Guid{};
    }

    AssignHolder* Holder() noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return nullptr;
        }

        auto resolved = borrowed.Value().Get();
        return resolved ? resolved.Value() : nullptr;
    }

    // holder를 첫 상태(next t0, anchorLink t1, group [t0, t1, t0], named {a: t0, b: t2})로 둔다.
    // 실패하면 처음 실패한 단계의 오류다.
    ErrorCode SetStart() noexcept {
        // 컨테이너 변경은 owner의 Borrow를 쥔 채 부른다.
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        AssignHolder* object = resolved.Value();

        const Result<void> steps[] = {
            registry.SetReference(access, holder, object->next, targets[0]),
            registry.SetReference(access, holder, object->anchorLink, targets[1]),
            registry.AddReference(access, holder, object->group, targets[0]),
            registry.AddReference(access, holder, object->group, targets[1]),
            registry.AddReference(access, holder, object->group, targets[0]),
            registry.SetMapReference(access, holder, object->named, StringView("a"), targets[0]),
            registry.SetMapReference(access, holder, object->named, StringView("b"), targets[2])};
        return FirstError(steps);
    }

    // holder를 편집 상태(next t2, anchorLink null, group [t2], named {a: t1, c: t0})로 둔다.
    ErrorCode SetEdited() noexcept {
        // 컨테이너 변경은 owner의 Borrow를 쥔 채 부른다.
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        AssignHolder* object = resolved.Value();

        const Result<void> steps[] = {
            registry.SetReference(access, holder, object->next, targets[2]),
            registry.SetReference(access, holder, object->anchorLink, ObjectHandle{}),
            registry.ClearReferences(access, holder, object->group),
            registry.AddReference(access, holder, object->group, targets[2]),
            registry.EraseMapReference(access, holder, object->named, StringView("b")),
            registry.SetMapReference(access, holder, object->named, StringView("a"), targets[1]),
            registry.SetMapReference(access, holder, object->named, StringView("c"), targets[0])};
        return FirstError(steps);
    }

    ErrorCode EraseNamed(StringView key) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        auto erased = registry.EraseMapReference(access, holder, resolved.Value()->named, key);
        return erased ? ErrorCode::None : erased.Error();
    }

    static ErrorCode FirstError(Span<const Result<void>> steps) noexcept {
        for (const Result<void>& step : steps) {
            if (!step) {
                return step.Error();
            }
        }

        return ErrorCode::None;
    }

    bool IsStart() noexcept {
        AssignHolder* object = Holder();
        if (!object || object->group.Size() != 3 || object->named.Count() != 2) {
            return false;
        }

        const ObjectHandle* a = object->named.Find(StringView("a"));
        const ObjectHandle* b = object->named.Find(StringView("b"));
        return object->next.Handle() == targets[0] && object->anchorLink.Handle() == targets[1] &&
               object->group[0] == targets[0] && object->group[1] == targets[1] &&
               object->group[2] == targets[0] && a && *a == targets[0] && b && *b == targets[2] &&
               !object->named.Contains(StringView("c"));
    }

    bool IsEdited() noexcept {
        AssignHolder* object = Holder();
        if (!object || object->group.Size() != 1 || object->named.Count() != 2) {
            return false;
        }

        const ObjectHandle* a = object->named.Find(StringView("a"));
        const ObjectHandle* c = object->named.Find(StringView("c"));
        return object->next.Handle() == targets[2] && object->anchorLink.Handle().IsNull() &&
               object->group[0] == targets[2] && a && *a == targets[1] && c && *c == targets[0] &&
               !object->named.Contains(StringView("b"));
    }

    static constexpr usize TargetCount = 3;

    SystemAllocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    EditObservers observers;
    RootRef<AssignHolder> holderRoot;
    ObjectHandle holder{};
    RootRef<AssignTarget> targetRoots[TargetCount];
    ObjectHandle targets[TargetCount] = {};
    Guid next{};
    Guid anchorLink{};
    Guid group{};
    Guid named{};
    Guid count{};
};

} // namespace

// 참조 기록 넷(next·ReadOnly anchorLink·group 중복 원소·named)을 참조만 있는 대상 하나로 적용하면
// 첫 상태로 돌아가고(ReadOnly도 되쓴다), 같은 기록을 다시 적용하면 redo, 한 번 더면 undo다. 단일
// 기록은 적용 뒤 반대쪽 handle을 담고, 배열 기록은 적용 전 내용을 담는다. 관찰자는 참조 필드를
// 받는다.
TEST(UndoReferences_RoundTripAllShapes) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    UndoWatcher watcher;
    REQUIRE(fixture.observers.Add(watcher));
    REQUIRE(fixture.SetStart() == ErrorCode::None);

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {fixture.next, fixture.anchorLink, fixture.group, fixture.named};
    UndoReferenceValue records[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                    UndoReferenceValue(objects), UndoReferenceValue(objects)};
    UndoReferenceValue* const boxes[] = {&records[0], &records[1], &records[2], &records[3]};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                      fields[index], records[index]));
        CHECK(records[index].FieldId() == fields[index]);
    }

    CHECK(records[0].Shape() == UndoReferenceShape::Single);
    CHECK(records[2].Shape() == UndoReferenceShape::Array);
    CHECK(records[3].Shape() == UndoReferenceShape::Map);
    REQUIRE(records[0].Handles().Size() == 1 && records[2].Handles().Size() == 3);
    CHECK(records[0].Handles()[0] == fixture.targets[0]);
    CHECK(records[3].Handles().Size() == 0);

    REQUIRE(fixture.SetEdited() == ErrorCode::None);
    REQUIRE(fixture.IsEdited());
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    auto undone = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(undone);
    CHECK(undone.Value().written == 1 && undone.Value().failed == 0);
    CHECK(fixture.IsStart());
    CHECK(records[0].Handles()[0] == fixture.targets[2]);
    CHECK(records[1].Handles()[0].IsNull());
    REQUIRE(records[2].Handles().Size() == 1);
    CHECK(records[2].Handles()[0] == fixture.targets[2]);
    CHECK(watcher.calls == 1 && watcher.events == 1);
    CHECK(watcher.firstReferences == 4 && watcher.firstValues == 0);

    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsEdited());
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsStart());
    CHECK(watcher.calls == 3);
}

// 기록 거부: 정적 배열 안 참조(slots)·StructRefArray(items)·값 필드(count) Unsupported, 없는 필드
// NotFound, 비어 있지 않은 기록·다른 allocator 기록 InvalidArgument(앞 기록은 그대로).
TEST(UndoReferences_CaptureRejectsShapesAndRecords) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const auto capture = [&](const char* name, UndoReferenceValue& out) noexcept {
        return ErrorOf(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                             name ? fixture.Id(name) : Guid{0x1234, 0x5678}, out));
    };

    UndoReferenceValue empty(objects);
    CHECK(capture("slots", empty) == ErrorCode::Unsupported);
    CHECK(capture("items", empty) == ErrorCode::Unsupported);
    CHECK(capture("count", empty) == ErrorCode::Unsupported);
    CHECK(capture(nullptr, empty) == ErrorCode::NotFound);
    CHECK(empty.IsEmpty());

    UndoReferenceValue kept(objects);
    REQUIRE(capture("next", kept) == ErrorCode::None);
    CHECK(capture("group", kept) == ErrorCode::InvalidArgument);
    CHECK(kept.Shape() == UndoReferenceShape::Single && kept.FieldId() == fixture.next);

    SystemAllocator foreign;
    UndoReferenceValue other(foreign);
    CHECK(capture("next", other) == ErrorCode::InvalidArgument);
    CHECK(other.IsEmpty());
    kept.Reset();
    CHECK(kept.IsEmpty());
}

// 대상 하나는 원자다: 배열 기록이 Discard된 대상을 담으면(묶음 게시의 새 대상 재확인 실패) 같은
// 대상의 값 자리(count)·단일 참조(next)·배열(group) 모두 그대로이고 기록도 그대로다(역교환). 다른
// 대상은 영향이 없다. 죽은 대상이 기록에서 빠지면 다시 적용된다.
TEST(UndoReferences_DeadTargetKeepsObjectAndRecords) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    AssignHolder* object = fixture.Holder();
    REQUIRE(object);
    object->count = 1;

    DetachedValue countValue(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, fixture.count,
                             countValue));
    UndoReferenceValue nextRecord(objects);
    UndoReferenceValue groupRecord(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.next,
                                  nextRecord));
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.group,
                                  groupRecord));
    REQUIRE(fixture.SetEdited() == ErrorCode::None);
    object = fixture.Holder();
    REQUIRE(object);
    object->count = 5;
    // group 기록의 t1(첫 상태 원소)을 Discard한다 — anchorLink는 편집 상태에서 null이라 걸리지
    // 않는다. named 편집 상태 a: t1은 먼저 지운다.
    REQUIRE(fixture.EraseNamed(StringView("a")) == ErrorCode::None);
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, fixture.targets[1]));

    const Guid valueFields[] = {fixture.count};
    DetachedValue* const values[] = {&countValue};
    const Guid referenceFields[] = {fixture.next, fixture.group};
    UndoReferenceValue* const references[] = {&nextRecord, &groupRecord};
    const UndoTarget targets[] = {
        {fixture.holder, valueFields, values, referenceFields, references}};
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 0 && applied.Value().failed == 1);
    CHECK(applied.Value().firstError == ErrorCode::StaleHandle ||
          applied.Value().firstError == ErrorCode::Destroyed);
    object = fixture.Holder();
    REQUIRE(object);
    CHECK(object->count == 5);
    CHECK(object->next.Handle() == fixture.targets[2]);
    REQUIRE(object->group.Size() == 1);
    CHECK(object->group[0] == fixture.targets[2]);
    REQUIRE(nextRecord.Handles().Size() == 1 && groupRecord.Handles().Size() == 3);
    CHECK(nextRecord.Handles()[0] == fixture.targets[0]);
    CHECK(groupRecord.Handles()[0] == fixture.targets[0]);
    CHECK(groupRecord.Handles()[1] == fixture.targets[1]);
    CHECK(!countValue.IsEmpty());

    // 배열 기록 없이(값·단일 참조만) 다시 적용하면 성공한다.
    const Guid nextOnly[] = {fixture.next};
    UndoReferenceValue* const nextBox[] = {&nextRecord};
    const UndoTarget retry[] = {{fixture.holder, valueFields, values, nextOnly, nextBox}};
    auto retried = ApplyUndo(fixture.registry, fixture.access, retry);
    REQUIRE(retried);
    CHECK(retried.Value().written == 1);
    object = fixture.Holder();
    REQUIRE(object);
    CHECK(object->count == 1 && object->next.Handle() == fixture.targets[0]);
    CHECK(nextRecord.Handles()[0] == fixture.targets[2]);
}

// 인자 거부는 아무것도 쓰지 않는다: 두 목록에 걸친 같은 필드, 참조 목록 길이 다름, 필드 ID가 다른
// 기록(준비 거부 — 그 대상만 실패), 빈 기록.
TEST(UndoReferences_RejectsInvalidReferenceTargets) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    DetachedValue countValue(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, fixture.count,
                             countValue));
    UndoReferenceValue nextRecord(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.next,
                                  nextRecord));
    REQUIRE(fixture.SetEdited() == ErrorCode::None);

    const Guid countField[] = {fixture.count};
    DetachedValue* const values[] = {&countValue};
    UndoReferenceValue* const references[] = {&nextRecord};
    // 값 목록의 count와 참조 목록의 count(기록은 next) — 같은 필드가 두 목록에 있다.
    const UndoTarget duplicated[] = {{fixture.holder, countField, values, countField, references}};
    CHECK(ErrorOf(ApplyUndo(fixture.registry, fixture.access, duplicated)) ==
          ErrorCode::InvalidArgument);
    const Guid twoFields[] = {fixture.next, fixture.group};
    const UndoTarget mismatch[] = {{fixture.holder, {}, {}, twoFields, references}};
    CHECK(ErrorOf(ApplyUndo(fixture.registry, fixture.access, mismatch)) ==
          ErrorCode::InvalidArgument);
    CHECK(fixture.IsEdited());

    // 필드 ID가 다른 기록은 그 대상의 준비 실패다(기록 그대로).
    const Guid groupField[] = {fixture.group};
    const UndoTarget wrongField[] = {{fixture.holder, {}, {}, groupField, references}};
    auto wrong = ApplyUndo(fixture.registry, fixture.access, wrongField);
    REQUIRE(wrong);
    CHECK(wrong.Value().failed == 1 && wrong.Value().firstError == ErrorCode::InvalidArgument);
    CHECK(fixture.IsEdited());
    CHECK(nextRecord.Handles()[0] == fixture.targets[0]);

    UndoReferenceValue emptyRecord(objects);
    UndoReferenceValue* const emptyBox[] = {&emptyRecord};
    const Guid nextField[] = {fixture.next};
    const UndoTarget empty[] = {{fixture.holder, {}, {}, nextField, emptyBox}};
    auto rejected = ApplyUndo(fixture.registry, fixture.access, empty);
    CHECK(!rejected || rejected.Value().failed == 1);
    CHECK(fixture.IsEdited());
}

} // namespace edit_undo_reference_tests_file

#endif
