#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// undo 참조 기록 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 ST4c3a): 강한
// 참조 최상위 필드(ObjectRef — ReadOnly 포함, ObjectRefArray, ObjectRefMap)의 기록·적용(undo →
// redo → undo), StructRefArray 원소의 기록·적용(ST4c3a2), 받지 않는 모양(정적 배열·값 필드)과 기록
// 인자 거부, 대상 하나의 원자 실패(죽은 대상 — 객체와 기록이 그대로, 값 자리와 함께), 참조만 있는
// 대상, 두 목록에 걸친 같은 필드, 클러스터 소속 owner의 장부(GC 설계 13.4절 묶음 게시).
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

// OnUndoApplied 안에서 AssignDetachedValues를 불러 결과를 남긴다(적용 중 Busy).
class NestedAssigner final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch&) noexcept override {
        if (registry != nullptr && target != nullptr) {
            auto assigned = AssignDetachedValues(*registry, *access, *target);
            nested = assigned ? ErrorCode::None : assigned.Error();
        }
    }

    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    const UndoTarget* target = nullptr;
    ErrorCode nested = ErrorCode::None;
};

// 모듈 타입 등록, AssignHolder 하나와 AssignTarget 셋, 필드 ID다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_, const RegistryOptions& options = {}) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x55524546, 1}, options), access(registry.OwnerAccess()),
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

        return FinishStart();
    }

    // 클러스터를 켠 Registry에서 시작한다: AssignTarget 루트의 클러스터에 holder·t0·t1이 소속이고
    // t2는 밖이다(루트만 RootRef로 쥔다 — 소속은 루트가 지킨다).
    bool StartClustered() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        ConstructionContext transaction(registry, access);
        auto root = transaction.Create<AssignTarget>(TypeIdOf<AssignTarget>());
        if (!root || !transaction.SetClusterRoot(root.Value())) {
            return false;
        }

        auto made =
            transaction.Create<AssignHolder>(TypeIdOf<AssignHolder>(), root.Value(), "holder");
        if (!made || !transaction.JoinCluster(made.Value(), root.Value())) {
            return false;
        }

        holder = made.Value();
        const StringView names[ClusteredTargets] = {"t0", "t1"};
        for (usize index = 0; index < ClusteredTargets; ++index) {
            auto target = transaction.Create<AssignTarget>(TypeIdOf<AssignTarget>(), root.Value(),
                                                           names[index]);
            if (!target || !transaction.JoinCluster(target.Value(), root.Value())) {
                return false;
            }

            targets[index] = target.Value();
        }

        const ObjectHandle roots[] = {root.Value()};
        RootRef<Object> held[1];
        if (!transaction.Commit(roots, held)) {
            return false;
        }

        clusterRoot = Move(held[0]);
        for (usize index = ClusteredTargets; index < TargetCount; ++index) {
            auto target =
                registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
            if (!target) {
                return false;
            }

            targetRoots[index] = Move(target.Value());
            targets[index] = targetRoots[index].Handle();
        }

        return FinishStart();
    }

    // 필드 ID를 찾고 관찰자 목록을 건다.
    bool FinishStart() noexcept {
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

    // owner(AssignHolder)의 Borrow를 쥔 채 edit(object)를 부른다(컨테이너 변경 계약).
    template <class F>
    ErrorCode EditHolder(ObjectHandle owner, F&& edit) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, owner);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        const Result<void> edited = edit(*resolved.Value());
        return edited ? ErrorCode::None : edited.Error();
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
    // StartClustered에서 클러스터 소속인 대상 수다(앞에서부터).
    static constexpr usize ClusteredTargets = 2;

    SystemAllocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    EditObservers observers;
    RootRef<Object> clusterRoot;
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

// 참조 기록 필드 수(next·anchorLink·group·named)와 클러스터 시작의 소속 수(루트·holder·t0·t1)다.
constexpr usize UndoReferenceFields = 4;
constexpr usize UndoClusterMembers = 4;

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

// 클러스터 소속 owner의 참조 undo·redo는 장부를 고친다(GC 설계 13.4절 묶음 게시, 개정 18): 같은
// 클러스터 대상(inCount)과 밖 대상(outCount)을 모든 모양(단일·ReadOnly·배열·Map)으로 되쓴 뒤
// Collect의 장부 검증(Debug — 어긋나면 Fatal)이 통과하고, holder 이탈(Trace로 몫을 뺀 뒤 outCount가
// 남거나 모자라면 Fatal)도 통과한다.
TEST(UndoReferences_ClusterMemberKeepsLedger) {
    SystemAllocator allocator;
    RegistryOptions options;
    options.clusters = true;
    options.verifyClusterLedger = true;
    Fixture fixture(allocator, options);
    REQUIRE(fixture.StartClustered());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    CHECK(fixture.registry.Stats().clusterMembers == UndoClusterMembers);

    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {fixture.next, fixture.anchorLink, fixture.group, fixture.named};
    UndoReferenceValue records[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                    UndoReferenceValue(objects), UndoReferenceValue(objects)};
    UndoReferenceValue* const boxes[] = {&records[0], &records[1], &records[2], &records[3]};
    for (usize index = 0; index < UndoReferenceFields; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                      fields[index], records[index]));
    }

    REQUIRE(fixture.SetEdited() == ErrorCode::None);
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsStart());
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsEdited());
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsStart());
    REQUIRE(fixture.registry.Collect(fixture.access));

    // holder 이탈: 남은 몫이 장부와 같아야 Fatal 없이 빠진다.
    REQUIRE(fixture.registry.RequestDestroy(fixture.access, fixture.holder));
    CHECK(fixture.registry.Stats().clusterMembers == UndoClusterMembers - 1);
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 기록 거부: 정적 배열 안 참조(slots)·값 필드(count) Unsupported, 없는 필드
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
// 대상의 값 자리(count)·단일 참조(next)·배열(group) 모두 그대로이고 기록도 그대로다(역교환). 뒤
// 대상(다른 holder)은 같은 준비 자리를 다시 써서 적용된다. 죽은 대상이 기록에서 빠지면 다시
// 적용된다.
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
    auto second =
        fixture.registry.NewObject<AssignHolder>(fixture.access, TypeIdOf<AssignHolder>(), {}, {});
    REQUIRE(second);
    const ObjectHandle other = second.Value().Handle();
    const auto setNext = [&](ObjectHandle owner, ObjectHandle target) noexcept {
        return fixture.EditHolder(owner, [&](AssignHolder& holder) noexcept {
            return fixture.registry.SetReference(fixture.access, owner, holder.next, target);
        });
    };
    REQUIRE(setNext(other, fixture.targets[0]) == ErrorCode::None);
    UndoReferenceValue otherRecord(objects);
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, other, fixture.next, otherRecord));
    REQUIRE(setNext(other, fixture.targets[2]) == ErrorCode::None);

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
    const Guid nextField[] = {fixture.next};
    UndoReferenceValue* const otherBox[] = {&otherRecord};
    const UndoTarget targets[] = {
        {fixture.holder, valueFields, values, referenceFields, references},
        {other, {}, {}, nextField, otherBox}};
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 1);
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
    REQUIRE(fixture.EditHolder(other, [&](AssignHolder& holder) noexcept {
        CHECK(holder.next.Handle() == fixture.targets[0]);
        return Result<void>::Success();
    }) == ErrorCode::None);
    CHECK(otherRecord.Handles()[0] == fixture.targets[2]);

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
    REQUIRE(rejected);
    CHECK(rejected.Value().failed == 1 &&
          rejected.Value().firstError == ErrorCode::InvalidArgument);
    CHECK(fixture.IsEdited());
}

// 같은 값과 실패 경로(17.11절 ST4c3a 리뷰 반영):
// - 단일 참조가 지금 값과 같으면 대상이 Discard됐어도 바꾸지 않고 같은 객체의 값 필드 undo가 된다.
// - Map 기록이 죽은 대상을 담으면 묶음 게시가 실패하고 Map·배열 기록 모두 역교환된다(사본 포인터).
// - 준비 중간 실패(앞 배열은 교환됨, 뒤 단일 참조의 새 대상이 죽음)도 앞 배열을 역교환한다.
TEST(UndoReferences_UnchangedAndPrepareFailures) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const ObjectHandle holder = fixture.holder;
    const ObjectHandle* targets = fixture.targets;
    const auto edit = [&](auto&& body) noexcept { return fixture.EditHolder(holder, body); };
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                object.count = 1;
                return fixture.registry.SetReference(fixture.access, holder, object.next,
                                                     targets[2]);
            }) == ErrorCode::None);

    DetachedValue countValue(objects);
    UndoReferenceValue nextRecord(objects);
    UndoReferenceValue groupRecord(objects);
    UndoReferenceValue namedRecord(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, holder, fixture.count, countValue));
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, holder, fixture.next, nextRecord));
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, holder, fixture.group,
                                  groupRecord));
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, holder, fixture.named,
                                  namedRecord));
    // 편집 상태: count 7, group 비움, named에서 b(t2) 지움. next는 t2 그대로다.
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                object.count = 7;
                auto cleared =
                    fixture.registry.ClearReferences(fixture.access, holder, object.group);
                if (!cleared) {
                    return cleared;
                }

                return fixture.registry.EraseMapReference(fixture.access, holder, object.named,
                                                          StringView("b"));
            }) == ErrorCode::None);
    fixture.targetRoots[2] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, targets[2]));

    // 같은 값의 단일 참조는 바꾸지 않는다 — 값 필드는 되돌려진다.
    const Guid countField[] = {fixture.count};
    DetachedValue* const countBox[] = {&countValue};
    const Guid nextField[] = {fixture.next};
    UndoReferenceValue* const nextBox[] = {&nextRecord};
    const UndoTarget same[] = {{holder, countField, countBox, nextField, nextBox}};
    auto kept = ApplyUndo(fixture.registry, fixture.access, same);
    REQUIRE(kept);
    CHECK(kept.Value().written == 1 && kept.Value().failed == 0);
    CHECK(nextRecord.Handles()[0] == targets[2]);
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                CHECK(object.count == 1 && object.next.Handle() == targets[2]);
                return Result<void>::Success();
            }) == ErrorCode::None);

    // Map 기록의 b: t2가 죽어 묶음 게시가 실패한다 — group·named 모두 역교환.
    const Guid containerFields[] = {fixture.group, fixture.named};
    UndoReferenceValue* const containerBoxes[] = {&groupRecord, &namedRecord};
    const UndoTarget containers[] = {{holder, {}, {}, containerFields, containerBoxes}};
    auto failed = ApplyUndo(fixture.registry, fixture.access, containers);
    REQUIRE(failed);
    CHECK(failed.Value().written == 0 && failed.Value().failed == 1);
    Array<ObjectHandle> named(objects);
    REQUIRE(namedRecord.AppendHandles(named));
    REQUIRE(named.Size() == 2);
    CHECK(named[0] == targets[0] && named[1] == targets[2]);
    REQUIRE(groupRecord.Handles().Size() == 3);
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                CHECK(object.group.Size() == 0 && object.named.Count() == 1);
                return Result<void>::Success();
            }) == ErrorCode::None);

    // 준비 중간 실패: group(교환됨) 뒤 next의 새 대상 t2가 죽었다(지금 값 t0과 다르다).
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                return fixture.registry.SetReference(fixture.access, holder, object.next,
                                                     targets[0]);
            }) == ErrorCode::None);
    const Guid midFields[] = {fixture.group, fixture.next};
    UndoReferenceValue* const midBoxes[] = {&groupRecord, &nextRecord};
    const UndoTarget middle[] = {{holder, {}, {}, midFields, midBoxes}};
    auto stopped = ApplyUndo(fixture.registry, fixture.access, middle);
    REQUIRE(stopped);
    CHECK(stopped.Value().failed == 1);
    REQUIRE(groupRecord.Handles().Size() == 3);
    CHECK(groupRecord.Handles()[1] == targets[1]);
    CHECK(nextRecord.Handles()[0] == targets[2]);
    REQUIRE(edit([&](AssignHolder& object) noexcept {
                CHECK(object.group.Size() == 0 && object.next.Handle() == targets[0]);
                return Result<void>::Success();
            }) == ErrorCode::None);
}

// 분리한 값을 다른 객체에 쓴다(31장 32.52절 c5b-D4 — 재생성의 엔진 필드 옮김): holder의 count 값
// 상자와 참조 기록 셋(next·group·named)을 같은 타입의 새 holder에 쓰면 새 holder가 그 값이 되고
// 원래 holder는 그대로다. undo가 아니라 관찰자 OnUndoApplied가 없다. 상자는 쓰기 전 새 holder 값을
// 담는다.
TEST(UndoReferences_AssignDetachedValuesToOtherObject) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    UndoWatcher watcher;
    REQUIRE(fixture.observers.Add(watcher));
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    AssignHolder* object = fixture.Holder();
    REQUIRE(object);
    object->count = 7;

    Allocator& objects = fixture.registry.ObjectAllocator();
    DetachedValue countValue(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, fixture.count,
                             countValue));
    const Guid referenceFields[] = {fixture.next, fixture.group, fixture.named};
    UndoReferenceValue records[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                    UndoReferenceValue(objects)};
    UndoReferenceValue* const references[] = {&records[0], &records[1], &records[2]};
    for (usize index = 0; index < 3; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                      referenceFields[index], records[index]));
    }

    auto second =
        fixture.registry.NewObject<AssignHolder>(fixture.access, TypeIdOf<AssignHolder>(), {}, {});
    REQUIRE(second);
    const ObjectHandle other = second.Value().Handle();
    const Guid valueFields[] = {fixture.count};
    DetachedValue* const values[] = {&countValue};
    const UndoTarget target{other, valueFields, values, referenceFields, references};
    REQUIRE(AssignDetachedValues(fixture.registry, fixture.access, target));
    CHECK(watcher.calls == 0);
    REQUIRE(fixture.EditHolder(other, [&](AssignHolder& holder) noexcept {
        CHECK(holder.count == 7);
        CHECK(holder.next.Handle() == fixture.targets[0]);
        CHECK(holder.group.Size() == 3);
        CHECK(holder.named.Count() == 2);
        const ObjectHandle* b = holder.named.Find(StringView("b"));
        CHECK(b && *b == fixture.targets[2]);
        return Result<void>::Success();
    }) == ErrorCode::None);
    CHECK(fixture.IsStart());
    // 상자는 쓰기 전 새 holder 값(빈 참조)을 담는다.
    REQUIRE(records[0].Handles().Size() == 1);
    CHECK(records[0].Handles()[0].IsNull());
    CHECK(records[1].Handles().Size() == 0);
}

// AssignDetachedValues 거부는 아무것도 쓰지 않는다: 필드 없음·길이 다름·두 목록에 걸친 같은 필드·빈
// 상자 InvalidArgument, 대상 타입에 없는 값 필드 NotFound, 참조 기록이 Discard된 대상을 담으면 그
// 오류(값 자리도 그대로), undo 적용 중(관찰자 안) Busy.
TEST(UndoReferences_AssignDetachedValuesRejects) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    AssignHolder* object = fixture.Holder();
    REQUIRE(object);
    object->count = 3;

    DetachedValue countValue(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, fixture.count,
                             countValue));
    UndoReferenceValue groupRecord(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.group,
                                  groupRecord));
    auto second =
        fixture.registry.NewObject<AssignHolder>(fixture.access, TypeIdOf<AssignHolder>(), {}, {});
    REQUIRE(second);
    const ObjectHandle other = second.Value().Handle();

    const Guid valueFields[] = {fixture.count};
    DetachedValue* const values[] = {&countValue};
    const Guid groupField[] = {fixture.group};
    UndoReferenceValue* const groupBox[] = {&groupRecord};
    const Guid countAsReference[] = {fixture.count};
    const UndoTarget none{other, {}, {}, {}, {}};
    const UndoTarget uneven{other, valueFields, {}, {}, {}};
    const UndoTarget twice{other, valueFields, values, countAsReference, groupBox};
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, none)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, uneven)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, twice)) ==
          ErrorCode::InvalidArgument);
    // 빈 상자 InvalidArgument, 그 필드가 없는 타입(AssignTarget) NotFound.
    DetachedValue emptyBox(objects);
    DetachedValue* const emptyValues[] = {&emptyBox};
    const UndoTarget empty{other, valueFields, emptyValues, {}, {}};
    const UndoTarget foreign{fixture.targets[0], valueFields, values, {}, {}};
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, empty)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, foreign)) ==
          ErrorCode::NotFound);
    CHECK(!countValue.IsEmpty());

    // group 기록의 t1을 Discard한다(값 자리 count도 쓰지 않는다 — 대상 하나는 원자).
    REQUIRE(fixture.SetEdited() == ErrorCode::None);
    REQUIRE(fixture.EraseNamed(StringView("a")) == ErrorCode::None);
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, fixture.targets[1]));
    const UndoTarget dead{other, valueFields, values, groupField, groupBox};
    const ErrorCode failed = ErrorOf(AssignDetachedValues(fixture.registry, fixture.access, dead));
    CHECK(failed == ErrorCode::StaleHandle || failed == ErrorCode::Destroyed);
    REQUIRE(fixture.EditHolder(other, [&](AssignHolder& holder) noexcept {
        CHECK(holder.count == 0);
        CHECK(holder.group.Size() == 0);
        return Result<void>::Success();
    }) == ErrorCode::None);
    CHECK(!countValue.IsEmpty());

    // undo 적용 중(관찰자 안)이면 Busy다.
    NestedAssigner nested;
    const UndoTarget valueOnly{other, valueFields, values, {}, {}};
    nested.registry = &fixture.registry;
    nested.access = &fixture.access;
    nested.target = &valueOnly;
    REQUIRE(fixture.observers.Add(nested));
    UndoReferenceValue nextRecord(objects);
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.next,
                                  nextRecord));
    const Guid nextField[] = {fixture.next};
    UndoReferenceValue* const nextBox[] = {&nextRecord};
    const UndoTarget undo[] = {{fixture.holder, {}, {}, nextField, nextBox}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, undo));
    CHECK(nested.nested == ErrorCode::Busy);
    fixture.observers.Remove(nested);
    REQUIRE(fixture.EditHolder(other, [&](AssignHolder& holder) noexcept {
        CHECK(holder.count == 0);
        return Result<void>::Success();
    }) == ErrorCode::None);
}

// StructRefArray(items)의 기대 원소 하나다.
struct ItemState {
    int32 weight = 0;
    StringView note;
    ObjectHandle link{};
};

bool ItemsAre(Fixture& fixture, Span<const ItemState> expected) noexcept {
    AssignHolder* object = fixture.Holder();
    if (!object || object->items.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        const auto& item = object->items[index];
        if (item.weight != expected[index].weight || !(item.note.View() == expected[index].note) ||
            !(item.link.Handle() == expected[index].link)) {
            return false;
        }
    }

    return true;
}

// items를 비우고 states로 채운다.
ErrorCode SetItems(Fixture& fixture, Span<const ItemState> states) noexcept {
    return fixture.EditHolder(fixture.holder, [&](AssignHolder& object) noexcept -> Result<void> {
        ObjectRegistry& registry = fixture.registry;
        while (object.items.Size() != 0) {
            if (auto removed = registry.RemoveElementAt(fixture.access, fixture.holder,
                                                        object.items, object.items.Size() - 1);
                !removed) {
                return removed;
            }
        }

        for (const ItemState& state : states) {
            auto index = registry.AddElement(fixture.access, fixture.holder, object.items);
            if (!index) {
                return Result<void>::Failure(index.Error());
            }

            auto& item = object.items[index.Value()];
            item.weight = state.weight;
            if (auto noted = item.note.TryAssign(state.note); !noted) {
                return noted;
            }

            if (auto linked =
                    registry.SetElementReference(fixture.access, fixture.holder, object.items,
                                                 index.Value(), item.link, state.link);
                !linked) {
                return linked;
            }
        }

        return Result<void>::Success();
    });
}

// StructRefArray 왕복: 원소 수·값 멤버·String·참조가 undo → redo → undo로 돌아온다. 기록은 원소의
// 깊은 복사라 편집에 물들지 않고, 빈 배열과 용량을 넘는 복원도 된다. 기록은 간선이 아니므로 적용
// 뒤의 GC 계수가 맞아야 Collect가 통과한다.
TEST(UndoReferences_StructArrayRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Allocator& objects = fixture.registry.ObjectAllocator();
    const ObjectHandle* t = fixture.targets;
    const Guid fields[] = {fixture.Id("items")};
    const ItemState start[] = {
        {1, "a", t[0]}, {2, "b", {}}, {3, "c", t[0]}, {4, "d", t[1]}, {5, "e", t[2]}};
    const ItemState edited[] = {{9, "a long note that needs its own buffer", t[1]}};
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);

    UndoReferenceValue record(objects);
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fields[0], record));
    CHECK(record.Shape() == UndoReferenceShape::StructArray && record.Handles().IsEmpty());
    Array<ObjectHandle> handles(allocator);
    REQUIRE(record.AppendHandles(handles));
    REQUIRE(handles.Size() == 5);
    CHECK(handles[0] == t[0] && handles[1].IsNull() && handles[4] == t[2]);

    REQUIRE(SetItems(fixture, edited) == ErrorCode::None);
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = ApplyUndo(fixture.registry, fixture.access, targets);
        REQUIRE(undone);
        CHECK(undone.Value().written == 1 && undone.Value().failed == 0);
        CHECK(ItemsAre(fixture, start));
        REQUIRE(fixture.registry.Collect(fixture.access));
        REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
        CHECK(ItemsAre(fixture, edited));
        REQUIRE(fixture.registry.Collect(fixture.access));
    }

    // 빈 배열도 기록하고 되돌린다.
    REQUIRE(SetItems(fixture, {}) == ErrorCode::None);
    UndoReferenceValue none(objects);
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fields[0], none));
    CHECK(none.Shape() == UndoReferenceShape::StructArray);
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);
    UndoReferenceValue* const noneBox[] = {&none};
    const UndoTarget clear[] = {{fixture.holder, {}, {}, fields, noneBox}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, clear));
    CHECK(ItemsAre(fixture, {}));
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, clear));
    CHECK(ItemsAre(fixture, start));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// StructRefArray의 객체 원자성: 새로 들어오는 대상이 죽었거나 기대 타입이 아니면 같은 객체의 다른
// 필드(count)까지 그대로이고 기록도 그대로다. 원인을 없애면 같은 기록이 적용된다.
TEST(UndoReferences_StructArrayFailureKeepsObjectAndRecord) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    Allocator& objects = fixture.registry.ObjectAllocator();
    const ObjectHandle* t = fixture.targets;
    const ItemState start[] = {{1, "a", t[0]}, {2, "b", t[1]}};
    const ItemState edited[] = {{7, "z", t[2]}};
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);
    fixture.Holder()->count = 1;

    const Guid valueFields[] = {fixture.count};
    const Guid fields[] = {fixture.Id("items")};
    DetachedValue countValue(objects);
    UndoReferenceValue record(objects);
    REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, fixture.count,
                             countValue));
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fields[0], record));
    REQUIRE(SetItems(fixture, edited) == ErrorCode::None);
    fixture.Holder()->count = 5;
    DetachedValue* const values[] = {&countValue};
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, valueFields, values, fields, boxes}};

    // t0 → holder(AssignHolder): AssignTarget 자리에 넣을 수 없다.
    struct Pair {
        ObjectHandle from;
        ObjectHandle to;
    };
    const auto replace = +[](void* user, ObjectHandle handle) noexcept {
        const auto& pair = *static_cast<const Pair*>(user);
        return handle == pair.from ? pair.to : handle;
    };
    Pair wrong{t[0], fixture.holder};
    REQUIRE(record.ReplaceTargets(replace, &wrong) == 1);
    auto refused = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(refused.Value().firstError == ErrorCode::TypeMismatch);
    CHECK(ItemsAre(fixture, edited) && fixture.Holder()->count == 5);

    Pair back{fixture.holder, t[0]};
    REQUIRE(record.ReplaceTargets(replace, &back) == 1);
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, t[1]));
    auto dead = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(dead);
    CHECK(dead.Value().written == 0 && dead.Value().failed == 1);
    CHECK(dead.Value().firstError == ErrorCode::StaleHandle ||
          dead.Value().firstError == ErrorCode::Destroyed);
    CHECK(ItemsAre(fixture, edited) && fixture.Holder()->count == 5);
    Array<ObjectHandle> handles(allocator);
    REQUIRE(record.AppendHandles(handles));
    REQUIRE(handles.Size() == 2);
    CHECK(handles[0] == t[0] && handles[1] == t[1]);

    // 죽은 대상을 끊으면 적용된다.
    Pair cut{t[1], ObjectHandle{}};
    REQUIRE(record.ReplaceTargets(replace, &cut) == 1);
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 0);
    const ItemState restored[] = {{1, "a", t[0]}, {2, "b", {}}};
    CHECK(ItemsAre(fixture, restored) && fixture.Holder()->count == 1);
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 지금 배열과 기록에 모두 있는 대상은 재확인하지 않는다: Discard된 대상을 그대로 쥔 원소가 다른
// 멤버(weight)의 되돌리기를 막지 않는다.
TEST(UndoReferences_StructArrayKeepsHeldDeadTarget) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ItemState start[] = {{1, "a", t[1]}, {2, "b", t[0]}};
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);
    const Guid fields[] = {fixture.Id("items")};
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fields[0], record));
    REQUIRE(fixture.EditHolder(fixture.holder, [](AssignHolder& object) noexcept {
        object.items[0].weight = 8;
        return Result<void>::Success();
    }) == ErrorCode::None);
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, t[1]));

    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 0);
    CHECK(ItemsAre(fixture, start));
}

// 클러스터 소속 owner: 원소 교체의 장부(빠지는 간선과 들어오는 간선)가 맞아야 이탈과 Collect가
// Fatal 없이 끝난다.
TEST(UndoReferences_StructArrayClusterLedger) {
    SystemAllocator allocator;
    RegistryOptions options;
    options.clusters = true;
    Fixture fixture(allocator, options);
    REQUIRE(fixture.StartClustered());
    const ObjectHandle* t = fixture.targets;
    const ItemState start[] = {{1, "a", t[0]}, {2, "b", t[2]}, {3, "c", t[0]}};
    const ItemState edited[] = {{4, "d", t[1]}, {5, "e", t[2]}};
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);
    const Guid fields[] = {fixture.Id("items")};
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(
        CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fields[0], record));
    REQUIRE(SetItems(fixture, edited) == ErrorCode::None);
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(ItemsAre(fixture, start));
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(ItemsAre(fixture, edited));
    REQUIRE(fixture.registry.RequestDestroy(fixture.access, fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 참조자 찾기: items 안 참조는 모양 StructArray로 필드와 수가 나온다.
TEST(UndoReferences_StructArrayReferrers) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ItemState start[] = {{1, "a", t[0]}, {2, "b", t[1]}, {3, "c", t[0]}};
    REQUIRE(SetItems(fixture, start) == ErrorCode::None);
    Array<StrongReferenceField> found(allocator);
    const ObjectHandle doomed[] = {t[0]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, doomed, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].owner == fixture.holder && found[0].field == fixture.Id("items"));
    CHECK(found[0].shape == UndoReferenceShape::StructArray && found[0].edgeCount == 2);
    CHECK(!found[0].required);
}

} // namespace edit_undo_reference_tests_file

#endif
