#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ObjectRefMapFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// struct 필드가 담은 ObjectRefArray·StructRefArray의 undo 기록 시험이다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절 ST4c3a4): 원소 수가 다른 두 내용의 왕복, 빈 배열, 그대로 남는
// 죽은 대상과 새로 들어오는 죽은 대상, 기대 타입 거부, 다른 Registry의 기록, 참조자 찾기와 교체,
// 할당 실패마다 객체와 기록이 그대로임, 기록하지 않는 ObjectRefMap 멤버.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignBundle;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignMixed;
using reflection_fixture::AssignTarget;
using reflection_fixture::RefMapHolder;
using reflection_fixture::RefMapTarget;

namespace edit_undo_struct_array_tests_file {

namespace {

// 할당 실패 시험이 도는 횟수의 상한이다(이 안에 모든 할당 지점을 지난다).
constexpr uint64 MaxAttempts = 200;

// parts 원소 하나의 내용이다.
struct PartSpec {
    int32 weight = 0;
    StringView note;
    ObjectHandle link{};
};

// AssignBundle 하나의 내용이다.
struct BundleSpec {
    int32 level = 0;
    ObjectHandle lead{};
    Span<const ObjectHandle> crew{};
    Span<const PartSpec> parts{};
};

template <class T>
Guid FieldNamed(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// AssignHolder 하나와 AssignTarget 넷이다(소멸: 객체 → Registry → 등록).
struct Fixture {
    Fixture() noexcept
        : failing(allocator), types(allocator), registration(types, allocator),
          registry(failing, types, {0x55535341, 1}), access(registry.OwnerAccess()) {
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

        bundle = FieldNamed<AssignHolder>("bundle");
        return !(bundle == Guid{});
    }

    // holder의 Borrow를 쥔 채 body(bundle)를 부른다.
    template <class F>
    bool With(F&& body) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return false;
        }

        auto resolved = borrowed.Value().Get();
        return resolved && body(resolved.Value()->bundle);
    }

    // bundle의 내용을 spec으로 바꾼다.
    bool Set(const BundleSpec& spec) noexcept {
        return With([&](AssignBundle& value) noexcept {
            value.level = spec.level;
            if (!registry.SetReference(access, holder, value.lead, spec.lead) ||
                !registry.ClearReferences(access, holder, value.crew) ||
                !registry.ClearElements(access, holder, value.parts)) {
                return false;
            }

            for (const ObjectHandle member : spec.crew) {
                if (!registry.AddReference(access, holder, value.crew, member)) {
                    return false;
                }
            }

            for (const PartSpec& part : spec.parts) {
                auto index = registry.AddElement(access, holder, value.parts);
                if (!index) {
                    return false;
                }

                AssignMixed& element = value.parts[index.Value()];
                element.weight = part.weight;
                if (!element.note.TryAssign(part.note) ||
                    !registry.SetElementReference(access, holder, value.parts, index.Value(),
                                                  element.link, part.link)) {
                    return false;
                }
            }

            return true;
        });
    }

    bool Is(const BundleSpec& spec) noexcept {
        return With([&](const AssignBundle& value) noexcept {
            if (value.level != spec.level || !(value.lead.Handle() == spec.lead) ||
                value.crew.Size() != spec.crew.Size() || value.parts.Size() != spec.parts.Size()) {
                return false;
            }

            for (usize index = 0; index < spec.crew.Size(); ++index) {
                if (!(value.crew[index] == spec.crew[index])) {
                    return false;
                }
            }

            for (usize index = 0; index < spec.parts.Size(); ++index) {
                const AssignMixed& element = value.parts[index];
                const PartSpec& part = spec.parts[index];
                if (element.weight != part.weight || element.note.View() != part.note ||
                    !(element.link.Handle() == part.link)) {
                    return false;
                }
            }

            return true;
        });
    }

    Result<void> Capture(UndoReferenceValue& out) noexcept {
        return CaptureUndoReferences(registry, access, holder, bundle, out);
    }

    Result<EditOutcome> Apply(UndoReferenceValue& record) noexcept {
        const Guid fields[] = {record.FieldId()};
        UndoReferenceValue* const boxes[] = {&record};
        const UndoTarget target[] = {{holder, {}, {}, fields, boxes}};
        return ApplyUndo(registry, access, target);
    }

    // 적용이 성공하고 bundle이 expected가 되며 간선 장부가 맞는지다.
    bool AppliesTo(UndoReferenceValue& record, const BundleSpec& expected) noexcept {
        auto applied = Apply(record);
        return applied && applied.Value().written == 1 && applied.Value().failed == 0 &&
               Is(expected) && registry.Collect(access).IsOk();
    }

    // 적용이 error로 실패하는지다.
    bool Refuses(UndoReferenceValue& record, ErrorCode error) noexcept {
        auto applied = Apply(record);
        return applied && applied.Value().written == 0 && applied.Value().failed == 1 &&
               applied.Value().firstError == error;
    }

    static constexpr usize TargetCount = 4;

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignHolder> holderRoot;
    ObjectHandle holder{};
    RootRef<AssignTarget> targetRoots[TargetCount];
    ObjectHandle targets[TargetCount] = {};
    Guid bundle{};
};

struct HandlePair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle SwapHandle(void* user, ObjectHandle handle) noexcept {
    const auto& pair = *static_cast<const HandlePair*>(user);
    return handle == pair.from ? pair.to : handle;
}

} // namespace

// 원소 수가 다른 두 내용과 빈 내용 사이를 되돌리고 다시 한다. 같은 대상이 여러 번 나오고 null이
// 섞여 있으며, 긴 쪽은 원소가 색인 용량을 넘는다.
TEST(UndoStructArray_RoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle longCrew[] = {t[0], t[1], ObjectHandle{}, t[0], t[2], t[1]};
    const PartSpec longParts[] = {{1, "first", t[1]},
                                  {2, "second", t[2]},
                                  {3, "", {}},
                                  {4, "fourth", t[1]},
                                  {5, "fifth", t[0]}};
    const BundleSpec large{7, t[0], longCrew, longParts};
    const ObjectHandle shortCrew[] = {t[3]};
    const PartSpec shortParts[] = {{9, "only", t[0]}};
    const BundleSpec small{8, t[3], shortCrew, shortParts};
    const BundleSpec empty{};
    const BundleSpec* const pairs[][2] = {
        {&large, &small}, {&small, &large}, {&large, &empty}, {&empty, &large}, {&empty, &empty}};
    for (const auto& pair : pairs) {
        REQUIRE(fixture.Set(*pair[0]));
        UndoReferenceValue record(fixture.registry.ObjectAllocator());
        REQUIRE(fixture.Capture(record));
        CHECK(record.Shape() == UndoReferenceShape::Struct);
        Array<ObjectHandle> handles(fixture.allocator);
        REQUIRE(record.AppendHandles(handles));
        CHECK(handles.Size() == 1 + pair[0]->crew.Size() + pair[0]->parts.Size());
        REQUIRE(fixture.Set(*pair[1]));
        for (uint32 round = 0; round < 2; ++round) {
            CHECK(fixture.AppliesTo(record, *pair[0]));
            CHECK(fixture.AppliesTo(record, *pair[1]));
        }
    }
}

// 기록이 쥔 대상은 간선이 아니다: 되돌린 뒤 배열만 가리키는 대상은 살아남고, 다시 하면 회수된다.
TEST(UndoStructArray_EdgesFollowTheLiveContents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle crew[] = {t[1]};
    const PartSpec parts[] = {{1, "a", t[2]}};
    const BundleSpec filled{1, {}, crew, parts};
    REQUIRE(fixture.Set(filled));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(record));
    REQUIRE(fixture.Set(BundleSpec{}));
    REQUIRE(fixture.AppliesTo(record, filled));
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    fixture.targetRoots[2] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.registry.AcquireType(fixture.access, t[1]) &&
          fixture.registry.AcquireType(fixture.access, t[2]));
    REQUIRE(fixture.AppliesTo(record, BundleSpec{}));
    CHECK(!fixture.registry.AcquireType(fixture.access, t[1]) &&
          !fixture.registry.AcquireType(fixture.access, t[2]));
}

// 죽은 대상: 자리를 옮겨도 배열에 그대로 남으면 받는다. 새로 들어오면 그 객체의 실패이고 객체와
// 기록은 그대로다.
TEST(UndoStructArray_DeadTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle crew[] = {t[1], t[0]};
    const PartSpec parts[] = {{1, "a", t[1]}, {2, "b", t[2]}};
    const BundleSpec recorded{1, {}, crew, parts};
    REQUIRE(fixture.Set(recorded));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(record));
    const ObjectHandle movedCrew[] = {t[2], t[1]};
    const PartSpec movedParts[] = {{3, "c", t[1]}};
    REQUIRE(fixture.Set(BundleSpec{2, {}, movedCrew, movedParts}));
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, t[1]));
    CHECK(fixture.AppliesTo(record, recorded));

    // 이제 기록은 옮긴 내용이고 t1을 쥔다. 객체의 t1을 비우면 기록의 t1은 새로 들어오는 죽은
    // 대상이다.
    REQUIRE(fixture.Set(BundleSpec{}));
    auto refused = fixture.Apply(record);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(refused.Value().firstError == ErrorCode::StaleHandle ||
          refused.Value().firstError == ErrorCode::Destroyed);
    CHECK(fixture.Is(BundleSpec{}));
    Array<ObjectHandle> handles(fixture.allocator);
    REQUIRE(record.AppendHandles(handles));
    CHECK(handles.Size() == 4);
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 배열의 새 대상이 원소의 기대 타입이 아니면 TypeMismatch이고, 다른 Registry의 기록은
// InvalidArgument다. 둘 다 객체는 그대로다.
TEST(UndoStructArray_RefusesWrongTypeAndOtherRegistry) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle crew[] = {t[0]};
    const PartSpec parts[] = {{1, "a", t[1]}};
    REQUIRE(fixture.Set(BundleSpec{1, {}, crew, parts}));
    const BundleSpec other{2, t[2], {}, {}};
    const ObjectHandle members[] = {t[0], t[1]};
    for (const ObjectHandle wronged : members) {
        UndoReferenceValue record(fixture.registry.ObjectAllocator());
        REQUIRE(fixture.Set(BundleSpec{1, {}, crew, parts}) && fixture.Capture(record));
        REQUIRE(fixture.Set(other));
        HandlePair wrong{wronged, fixture.holder};
        REQUIRE(record.ReplaceTargets(&SwapHandle, &wrong) == 1);
        CHECK(fixture.Refuses(record, ErrorCode::TypeMismatch));
        CHECK(fixture.Is(other));
        HandlePair back{fixture.holder, wronged};
        REQUIRE(record.ReplaceTargets(&SwapHandle, &back) == 1);
        CHECK(fixture.AppliesTo(record, BundleSpec{1, {}, crew, parts}));
    }

    Fixture source;
    REQUIRE(source.Start());
    const ObjectHandle foreignCrew[] = {source.targets[0]};
    REQUIRE(source.Set(BundleSpec{3, {}, foreignCrew, {}}));
    UndoReferenceValue foreign(source.registry.ObjectAllocator());
    REQUIRE(source.Capture(foreign));
    REQUIRE(fixture.Set(other));
    CHECK(fixture.Refuses(foreign, ErrorCode::InvalidArgument));
    CHECK(fixture.Is(other));
}

// 참조자 찾기가 배열 안 간선을 모두 세고, 참조 교체가 배열 안 참조만 바꾼다.
TEST(UndoStructArray_ReferrersAndReplace) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle crew[] = {t[0], t[1], t[0]};
    const PartSpec parts[] = {{1, "a", t[0]}, {2, "b", t[2]}};
    REQUIRE(fixture.Set(BundleSpec{1, t[1], crew, parts}));
    Array<StrongReferenceField> found(fixture.allocator);
    const ObjectHandle first[] = {t[0]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].field == fixture.bundle && found[0].shape == UndoReferenceShape::Struct);
    CHECK(found[0].edgeCount == 3 && !found[0].required);

    const ObjectReplacement pairs[] = {{t[0], t[3]}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.fields == 1 && outcome.handles == 3);
    const ObjectHandle replacedCrew[] = {t[3], t[1], t[3]};
    const PartSpec replacedParts[] = {{1, "a", t[3]}, {2, "b", t[2]}};
    CHECK(fixture.Is(BundleSpec{1, t[1], replacedCrew, replacedParts}));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 할당 실패: 기록은 실패마다 빈 기록이고, 적용은 실패마다 객체와 기록이 그대로다. 실패가 없어지는
// 회차에 성공한다(모든 할당 지점을 지났다).
TEST(UndoStructArray_AllocationFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    const ObjectHandle crew[] = {t[0], t[1], t[0]};
    const PartSpec parts[] = {{1, "a note longer than the inline text of a string", t[1]},
                              {2, "b", t[2]}};
    const BundleSpec filled{1, t[1], crew, parts};
    const ObjectHandle otherCrew[] = {t[3], t[0]};
    const PartSpec otherParts[] = {{5, "c", t[2]}};
    const BundleSpec other{2, t[0], otherCrew, otherParts};
    REQUIRE(fixture.Set(filled));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto captured = fixture.Capture(record);
        fixture.failing.DisableFailure();
        if (captured) {
            break;
        }

        CHECK(captured.Error() == ErrorCode::OutOfMemory);
        REQUIRE(record.IsEmpty());
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    Array<ObjectHandle> recorded(fixture.allocator);
    REQUIRE(record.AppendHandles(recorded));
    REQUIRE(fixture.Set(other));
    for (attempt = 1; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto applied = fixture.Apply(record);
        fixture.failing.DisableFailure();
        if (applied && applied.Value().failed == 0) {
            break;
        }

        REQUIRE(fixture.Is(other));
        Array<ObjectHandle> handles(fixture.allocator);
        REQUIRE(record.AppendHandles(handles));
        REQUIRE(handles == recorded);
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    CHECK(fixture.Is(filled));
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.AppliesTo(record, other));
}

// ObjectRefMap을 담은 struct는 기록하지 않는다(일부만 기록하지 않고 Unsupported). 그 안의 강한
// 참조는 참조자 찾기에서 모양 None으로 남는다.
TEST(UndoStructArray_ReferenceMapMemberIsUnsupported) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectRegistry& registry = fixture.registry;
    auto holder =
        registry.NewObject<RefMapHolder>(fixture.access, TypeIdOf<RefMapHolder>(), {}, {});
    auto target =
        registry.NewObject<RefMapTarget>(fixture.access, TypeIdOf<RefMapTarget>(), {}, {});
    REQUIRE(holder && target);
    const ObjectHandle owner = holder.Value().Handle();
    const ObjectHandle held = target.Value().Handle();
    {
        auto borrowed = registry.Resolve<RefMapHolder>(fixture.access, owner);
        REQUIRE(borrowed);
        auto object = borrowed.Value().Get();
        REQUIRE(object);
        REQUIRE(registry.SetMapReference(fixture.access, owner, object.Value()->bundle.byName,
                                         Name(), held));
    }

    UndoReferenceValue record(registry.ObjectAllocator());
    auto captured = CaptureUndoReferences(registry, fixture.access, owner,
                                          FieldNamed<RefMapHolder>("bundle"), record);
    REQUIRE(!captured);
    CHECK(captured.Error() == ErrorCode::Unsupported);
    CHECK(record.IsEmpty());
    Array<StrongReferenceField> found(fixture.allocator);
    const ObjectHandle targets[] = {held};
    REQUIRE(CollectStrongReferrers(registry, fixture.access, targets, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].shape == UndoReferenceShape::None && found[0].edgeCount == 1);
}

} // namespace edit_undo_struct_array_tests_file

#endif
