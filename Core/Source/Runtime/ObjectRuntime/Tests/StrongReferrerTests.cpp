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

// 강한 참조자 찾기와 기록 끊기 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절
// ST4c3c): ObjectRegistry::FindStrongReferrers의 간선 수, CollectStrongReferrers의 필드 대응(기록할
// 수 없는 자리는 모양 None), UndoReferenceValue::ReplaceTargets와 끊은 기록의 적용·복원. 참조
// 교체(ReplaceReferences — Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.32절 EI6c2a)도 여기다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignTarget;

namespace strong_referrer_tests_file {

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 모듈 타입 등록, AssignHolder 하나와 AssignTarget 셋, 필드 ID다(소멸: 객체 → Registry → 등록).
struct Fixture {
    explicit Fixture(SystemAllocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x53524546, 1}), access(registry.OwnerAccess()) {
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
        return !(next == Guid{}) && !(anchorLink == Guid{}) && !(group == Guid{}) &&
               !(named == Guid{});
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

    // holder를 첫 상태(next t0, anchorLink t1, group [t0, t1, t0], named {a: t0, b: t2})로 둔다.
    ErrorCode SetStart() noexcept {
        return EditHolder(holder, [this](AssignHolder& object) noexcept {
            const Result<void> steps[] = {
                registry.SetReference(access, holder, object.next, targets[0]),
                registry.SetReference(access, holder, object.anchorLink, targets[1]),
                registry.AddReference(access, holder, object.group, targets[0]),
                registry.AddReference(access, holder, object.group, targets[1]),
                registry.AddReference(access, holder, object.group, targets[0]),
                registry.SetMapReference(access, holder, object.named, StringView("a"), targets[0]),
                registry.SetMapReference(access, holder, object.named, StringView("b"),
                                         targets[2])};
            for (const Result<void>& step : steps) {
                if (!step) {
                    return Result<void>::Failure(step.Error());
                }
            }

            return Result<void>::Success();
        });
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
               object->group[2] == targets[0] && a && *a == targets[0] && b && *b == targets[2];
    }

    static constexpr usize TargetCount = 3;

    SystemAllocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignHolder> holderRoot;
    ObjectHandle holder{};
    RootRef<AssignTarget> targetRoots[TargetCount];
    ObjectHandle targets[TargetCount] = {};
    Guid next{};
    Guid anchorLink{};
    Guid group{};
    Guid named{};
};

ObjectHandle CutFirstTarget(void* user, ObjectHandle handle) noexcept {
    return handle == *static_cast<const ObjectHandle*>(user) ? ObjectHandle{} : handle;
}

// 새 AssignTarget·AssignHolder를 만들어 roots에 쥐고 handle을 돌려준다(실패면 null).
template <class T>
ObjectHandle MakeKept(Fixture& fixture, Array<RootRef<Object>>& roots) noexcept {
    auto made = fixture.registry.NewObject<T>(fixture.access, TypeIdOf<T>(), {}, {});
    if (!made) {
        return ObjectHandle{};
    }

    const ObjectHandle handle = made.Value().Handle();
    auto pinned = fixture.registry.TryPin<Object>(fixture.access, handle);
    if (!pinned || !roots.TryPushBack(Move(pinned.Value()))) {
        return ObjectHandle{};
    }

    return handle;
}

// 적용 통지(OnUndoApplied) 수와 쓴 대상 수를 센다.
class UndoCounter final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        ++batches;
        for (const EditObjectResult& result : batch.results) {
            written += result.write == EditWriteState::Written ? 1 : 0;
        }
    }

    uint32 batches = 0;
    uint32 written = 0;
};

// owner의 next 필드를 target으로 둔다.
ErrorCode SetNext(Fixture& fixture, ObjectHandle owner, ObjectHandle target) noexcept {
    return fixture.EditHolder(owner, [&](AssignHolder& object) noexcept {
        return fixture.registry.SetReference(fixture.access, owner, object.next, target);
    });
}

// owner의 next 필드 handle이다(읽지 못하면 null).
ObjectHandle NextOf(Fixture& fixture, ObjectHandle owner) noexcept {
    auto borrowed = fixture.registry.Resolve<AssignHolder>(fixture.access, owner);
    if (!borrowed) {
        return ObjectHandle{};
    }

    auto resolved = borrowed.Value().Get();
    return resolved ? resolved.Value()->next.Handle() : ObjectHandle{};
}

} // namespace

// 강한 참조자 찾기(17.11절 ST4c3c): 대상마다 owner의 강한 간선 수를 센다(같은 원소 두 번은 2, 대상
// 목록의 중복은 한 번). 가리키는 객체가 없으면 결과가 없고, null 대상은 InvalidArgument다. 약한
// 참조(peer)는 세지 않는다.
TEST(StrongReferrers_FindCountsEdges) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(fixture.EditHolder(fixture.holder, [&](AssignHolder& object) noexcept {
        object.peer = WeakObjectRef<AssignTarget>(targets[2]);
        return Result<void>::Success();
    }) == ErrorCode::None);

    Array<StrongReferrer> found(allocator);
    // next 1 + group 2 + named 1
    const ObjectHandle first[] = {targets[0]};
    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, first, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].owner == fixture.holder && found[0].edgeCount == 4);

    // t0 두 번 + t2(named b 1 — 약한 peer는 세지 않는다)
    found.Clear();
    const ObjectHandle repeated[] = {targets[0], targets[2], targets[0]};
    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, repeated, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].edgeCount == 5);

    // 아무도 가리키지 않는 대상(holder 자신)은 결과가 없고 out 앞 내용은 그대로다.
    const ObjectHandle unreferenced[] = {fixture.holder};
    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, unreferenced, found));
    CHECK(found.Size() == 1);
    const ObjectHandle withNull[] = {targets[1], ObjectHandle{}};
    CHECK(ErrorOf(fixture.registry.FindStrongReferrers(fixture.access, withNull, found)) ==
          ErrorCode::InvalidArgument);
    CHECK(found.Size() == 1);
}

// 생성 트랜잭션이 열려 있으면 Busy다(staged 객체의 참조는 순회에서 빠진다 — c1 리뷰). 닫히면 다시
// 찾는다.
TEST(StrongReferrers_BusyDuringConstruction) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Array<StrongReferrer> found(allocator);
    const ObjectHandle first[] = {fixture.targets[0]};
    {
        ConstructionContext open(fixture.registry, fixture.access);
        CHECK(ErrorOf(fixture.registry.FindStrongReferrers(fixture.access, first, found)) ==
              ErrorCode::Busy);
        CHECK(found.IsEmpty());
    }

    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, first, found));
    CHECK(found.Size() == 1);
}

// 필드 대응: 대상이 든 최상위 참조 필드마다 (owner, 필드, 모양, 수)를 내고(owner 끝에), 기록할 수
// 없는 자리(정적 배열 slots의 두 칸)의 간선은 모양 None 항목 하나로 합쳐 낸다. 배열을 담은 struct
// bundle은 기록할 수 있으므로 모양 Struct다(17.11절 ST4c3a4).
TEST(StrongReferrers_CollectMapsFieldsAndUnsupported) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    const ObjectHandle* targets = fixture.targets;
    Array<StrongReferenceField> found(allocator);
    const ObjectHandle first[] = {targets[0]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    // 스키마 순서는 선언 순서와 다를 수 있다 — 필드로 찾는다.
    auto entryOf = [&found](Guid field) noexcept -> const StrongReferenceField* {
        for (const StrongReferenceField& entry : found) {
            if (entry.field == field) {
                return &entry;
            }
        }

        return nullptr;
    };
    REQUIRE(found.Size() == 3);
    const StrongReferenceField* next = entryOf(fixture.next);
    const StrongReferenceField* group = entryOf(fixture.group);
    const StrongReferenceField* named = entryOf(fixture.named);
    REQUIRE(next && group && named);
    CHECK(next->owner == fixture.holder && group->owner == fixture.holder);
    CHECK(next->shape == UndoReferenceShape::Single && next->edgeCount == 1);
    CHECK(group->shape == UndoReferenceShape::Array && group->edgeCount == 2);
    CHECK(named->shape == UndoReferenceShape::Map && named->edgeCount == 1);

    REQUIRE(fixture.EditHolder(fixture.holder, [&](AssignHolder& object) noexcept {
        for (ObjectRef<AssignTarget>& slot : object.slots) {
            if (auto set =
                    fixture.registry.SetReference(fixture.access, fixture.holder, slot, targets[0]);
                !set) {
                return set;
            }
        }

        return fixture.registry.SetReference(fixture.access, fixture.holder, object.bundle.lead,
                                             targets[0]);
    }) == ErrorCode::None);
    found.Clear();
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    REQUIRE(found.Size() == 5);
    const StrongReferenceField* bundle = entryOf(fixture.Id("bundle"));
    REQUIRE(bundle);
    CHECK(bundle->owner == fixture.holder && bundle->shape == UndoReferenceShape::Struct);
    CHECK(bundle->edgeCount == 1);
    CHECK(found[4].owner == fixture.holder && found[4].field == Guid{});
    CHECK(found[4].shape == UndoReferenceShape::None && found[4].edgeCount == 2);

    // 아무도 가리키지 않으면 비어 있다.
    found.Clear();
    const ObjectHandle unreferenced[] = {fixture.holder};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, unreferenced, found));
    CHECK(found.IsEmpty());
}

// 기록 끊기: ReplaceTargets(null을 돌려주는 replace)는 맞는 handle만 null로 바꾼다(배열 길이·Map 키
// 그대로, 빈 기록 0). 끊은 기록을 적용하면 객체는 끊긴 내용(ReadOnly anchorLink 포함)이 되고 기록은
// 끊기 전 내용을 담는다 — 다시 적용하면 되돌아간다.
TEST(UndoReferences_ReplaceTargetsCutsAndRestores) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Allocator& objects = fixture.registry.ObjectAllocator();
    const Guid fields[] = {fixture.next, fixture.anchorLink, fixture.group, fixture.named};
    UndoReferenceValue records[] = {UndoReferenceValue(objects), UndoReferenceValue(objects),
                                    UndoReferenceValue(objects), UndoReferenceValue(objects)};
    UndoReferenceValue* const boxes[] = {&records[0], &records[1], &records[2], &records[3]};
    for (usize index = 0; index < 4; ++index) {
        REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                      fields[index], records[index]));
    }

    UndoReferenceValue empty(objects);
    ObjectHandle doomed = fixture.targets[0];
    CHECK(empty.ReplaceTargets(&CutFirstTarget, &doomed) == 0);
    CHECK(records[0].ReplaceTargets(&CutFirstTarget, &doomed) == 1);
    CHECK(records[1].ReplaceTargets(&CutFirstTarget, &doomed) == 0);
    CHECK(records[2].ReplaceTargets(&CutFirstTarget, &doomed) == 2);
    CHECK(records[3].ReplaceTargets(&CutFirstTarget, &doomed) == 1);
    REQUIRE(records[2].Handles().Size() == 3);
    CHECK(records[2].Handles()[0].IsNull() && records[2].Handles()[1] == fixture.targets[1]);
    CHECK(records[2].Handles()[2].IsNull());
    // 이미 null로 바꾼 것은 다시 세지 않는다.
    CHECK(records[2].ReplaceTargets(&CutFirstTarget, &doomed) == 0);

    // anchorLink(ReadOnly)도 t1을 끊는다.
    ObjectHandle second = fixture.targets[1];
    CHECK(records[1].ReplaceTargets(&CutFirstTarget, &second) == 1);

    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    auto cut = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(cut);
    CHECK(cut.Value().written == 1);
    {
        AssignHolder* object = fixture.Holder();
        REQUIRE(object);
        CHECK(object->next.Handle().IsNull() && object->anchorLink.Handle().IsNull());
        REQUIRE(object->group.Size() == 3);
        CHECK(object->group[0].IsNull() && object->group[1] == fixture.targets[1]);
        CHECK(object->group[2].IsNull());
        REQUIRE(object->named.Count() == 2);
        const ObjectHandle* a = object->named.Find(StringView("a"));
        const ObjectHandle* b = object->named.Find(StringView("b"));
        CHECK(a && a->IsNull() && b && *b == fixture.targets[2]);
    }

    Array<StrongReferrer> left(allocator);
    const ObjectHandle first[] = {fixture.targets[0]};
    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, first, left));
    CHECK(left.IsEmpty());

    REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
    CHECK(fixture.IsStart());
}

// 참조 교체(32.32절 c2-D4): Single·Array·Map 값의 from을 to로 바꾸고(ReadOnly anchorLink 포함, Map
// 키 그대로), 바꾸지 않은 handle은 그대로다. 결과는 쓴 owner·필드·handle 수이고, 적용 통지가
// 나간다(c2-D5). 바꾼 뒤 from을 가리키는 강한 참조는 없다.
TEST(ReplaceReferences_ReplacesTopLevelFields) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Array<RootRef<Object>> roots(allocator);
    const ObjectHandle fresh0 = MakeKept<AssignTarget>(fixture, roots);
    const ObjectHandle fresh1 = MakeKept<AssignTarget>(fixture, roots);
    REQUIRE(!fresh0.IsNull() && !fresh1.IsNull());
    EditObservers observers(allocator);
    UndoCounter counter;
    REQUIRE(observers.Add(counter));
    fixture.registry.SetEditObservers(&observers);

    const ObjectReplacement pairs[] = {{fixture.targets[0], fresh0}, {fixture.targets[1], fresh1}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.fields == 4 && outcome.handles == 6);
    CHECK(outcome.externalFields == 0 && outcome.unreverted == 0);
    CHECK(counter.batches == 1 && counter.written == 1);
    {
        AssignHolder* object = fixture.Holder();
        REQUIRE(object);
        CHECK(object->next.Handle() == fresh0 && object->anchorLink.Handle() == fresh1);
        REQUIRE(object->group.Size() == 3);
        CHECK(object->group[0] == fresh0 && object->group[1] == fresh1);
        CHECK(object->group[2] == fresh0);
        REQUIRE(object->named.Count() == 2);
        const ObjectHandle* a = object->named.Find(StringView("a"));
        const ObjectHandle* b = object->named.Find(StringView("b"));
        CHECK(a && *a == fresh0 && b && *b == fixture.targets[2]);
    }

    Array<StrongReferrer> left(allocator);
    const ObjectHandle olds[] = {fixture.targets[0], fixture.targets[1]};
    REQUIRE(fixture.registry.FindStrongReferrers(fixture.access, olds, left));
    CHECK(left.IsEmpty());

    // 가리키는 참조가 없으면 아무것도 쓰지 않는다.
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 0 && outcome.handles == 0);
    CHECK(counter.batches == 1);
    fixture.registry.SetEditObservers(nullptr);
}

// 거르기: from 집합 자신인 owner(곧 사라진다) 안의 참조와 filter가 거른 필드는 두고 나머지만
// 바꾼다.
TEST(ReplaceReferences_SkipsReplacedOwnersAndFiltered) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Array<RootRef<Object>> roots(allocator);
    const ObjectHandle fresh = MakeKept<AssignTarget>(fixture, roots);
    const ObjectHandle other = MakeKept<AssignHolder>(fixture, roots);
    const ObjectHandle otherNext = MakeKept<AssignHolder>(fixture, roots);
    REQUIRE(!fresh.IsNull() && !other.IsNull() && !otherNext.IsNull());
    REQUIRE(SetNext(fixture, other, fixture.targets[0]) == ErrorCode::None);

    // holder는 from 집합이라 그 안의 t0 참조는 그대로이고, other의 next만 바뀐다.
    const ObjectReplacement withOwner[] = {{fixture.targets[0], fresh},
                                           {fixture.holder, otherNext}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(
        ReplaceReferences(fixture.registry, fixture.access, withOwner, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.handles == 1);
    CHECK(fixture.IsStart());
    CHECK(NextOf(fixture, other) == fresh);

    // filter가 group을 거르면 next·named만 바뀐다.
    const auto skipGroup = +[](void* user, ObjectHandle, Guid field) noexcept {
        return !(field == *static_cast<const Guid*>(user));
    };
    const ObjectReplacement pairs[] = {{fixture.targets[0], fresh}};
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, skipGroup, &fixture.group,
                              outcome));
    CHECK(outcome.owners == 1 && outcome.fields == 2 && outcome.handles == 2);
    AssignHolder* object = fixture.Holder();
    REQUIRE(object);
    CHECK(object->next.Handle() == fresh);
    REQUIRE(object->group.Size() == 3);
    CHECK(object->group[0] == fixture.targets[0] && object->group[2] == fixture.targets[0]);
    const ObjectHandle* a = object->named.Find(StringView("a"));
    CHECK(a && *a == fresh);
}

// 필드로 설명되지 않은 간선(정적 배열 slots)이 남으면 아무것도 쓰지 않고 Unsupported다. 검사 오류는
// InvalidArgument다(빈 목록·null·from = to·from 중복·to가 from 집합).
TEST(ReplaceReferences_RefusesUnsupportedAndInvalid) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Array<RootRef<Object>> roots(allocator);
    const ObjectHandle fresh = MakeKept<AssignTarget>(fixture, roots);
    REQUIRE(!fresh.IsNull());
    REQUIRE(fixture.EditHolder(fixture.holder, [&](AssignHolder& object) noexcept {
        return fixture.registry.SetReference(fixture.access, fixture.holder, object.slots[1],
                                             fixture.targets[0]);
    }) == ErrorCode::None);

    const ObjectReplacement pairs[] = {{fixture.targets[0], fresh}};
    ReferenceReplaceOutcome outcome;
    CHECK(ErrorOf(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr,
                                    outcome)) == ErrorCode::Unsupported);
    CHECK(fixture.IsStart());
    CHECK(outcome.owners == 0);

    const ObjectHandle* t = fixture.targets;
    const ObjectReplacement nullFrom[] = {{ObjectHandle{}, fresh}};
    const ObjectReplacement nullTo[] = {{t[0], ObjectHandle{}}};
    const ObjectReplacement same[] = {{t[0], t[0]}};
    const ObjectReplacement twice[] = {{t[0], fresh}, {t[0], t[2]}};
    const ObjectReplacement chained[] = {{t[0], t[1]}, {t[1], fresh}};
    const Span<const ObjectReplacement> invalid[] = {{}, nullFrom, nullTo, same, twice, chained};
    for (const Span<const ObjectReplacement> request : invalid) {
        CHECK(ErrorOf(ReplaceReferences(fixture.registry, fixture.access, request, nullptr, nullptr,
                                        outcome)) == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.IsStart());
}

// 대상별 실패(32.32절 c2-D4 5): to가 필드의 기대 타입이 아니면 그 owner는 쓰이지 않고, 쓰인 owner는
// 같은 기록으로 되돌아가 첫 오류로 실패한다(적용 통지 둘 — 적용·되돌리기). ApplyUndo의 대상별 결과
// 길이가 대상 수와 다르면 InvalidArgument다.
TEST(ReplaceReferences_FailedOwnerRevertsWritten) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.SetStart() == ErrorCode::None);
    Array<RootRef<Object>> roots(allocator);
    const ObjectHandle other = MakeKept<AssignHolder>(fixture, roots);
    const ObjectHandle wrong = MakeKept<AssignHolder>(fixture, roots);
    REQUIRE(!other.IsNull() && !wrong.IsNull());
    REQUIRE(SetNext(fixture, other, fixture.targets[0]) == ErrorCode::None);
    EditObservers observers(allocator);
    UndoCounter counter;
    REQUIRE(observers.Add(counter));
    fixture.registry.SetEditObservers(&observers);

    // 모든 owner가 같은 실패면 쓴 owner가 없어 되돌리기 없이 실패한다.
    const ObjectReplacement mistyped[] = {{fixture.targets[0], wrong}};
    ReferenceReplaceOutcome outcome;
    CHECK(ErrorOf(ReplaceReferences(fixture.registry, fixture.access, mistyped, nullptr, nullptr,
                                    outcome)) == ErrorCode::TypeMismatch);
    CHECK(counter.batches == 1 && counter.written == 0);
    CHECK(fixture.IsStart());
    CHECK(NextOf(fixture, other) == fixture.targets[0]);

    // holder를 encode 고정하면 holder만 실패하고 other는 쓰였다가 되돌아간다.
    Array<RootRef<Object>> fresh(allocator);
    const ObjectHandle replacement = MakeKept<AssignTarget>(fixture, fresh);
    REQUIRE(!replacement.IsNull());
    counter.batches = 0;
    counter.written = 0;
    {
        auto pin = fixture.registry.PinForEncode(fixture.access, fixture.holder);
        REQUIRE(pin);
        const ObjectReplacement pairs[] = {{fixture.targets[0], replacement}};
        const ErrorCode failed = ErrorOf(
            ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
        CHECK(failed != ErrorCode::None);
        CHECK(outcome.unreverted == 0);
        CHECK(counter.batches == 2 && counter.written == 2);
    }

    CHECK(fixture.IsStart());
    CHECK(NextOf(fixture, other) == fixture.targets[0]);
    fixture.registry.SetEditObservers(nullptr);

    // ApplyUndo 대상별 결과 길이 검사.
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.next,
                                  record));
    UndoReferenceValue* const boxes[] = {&record};
    const Guid fields[] = {fixture.next};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    ErrorCode results[2] = {ErrorCode::Busy, ErrorCode::Busy};
    CHECK(ErrorOf(ApplyUndo(fixture.registry, fixture.access, targets, Span<ErrorCode>(results))) ==
          ErrorCode::InvalidArgument);
    auto applied =
        ApplyUndo(fixture.registry, fixture.access, targets, Span<ErrorCode>(results, 1));
    REQUIRE(applied);
    CHECK(results[0] == ErrorCode::None && results[1] == ErrorCode::Busy);
}

} // namespace strong_referrer_tests_file

#endif
