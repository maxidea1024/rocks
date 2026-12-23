#include <ReflectionTestFixtures/AssignFixture.generated.h>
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

// StructRefArray undo 기록의 원소 모양 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md
// 17.11절 ST4c3a2): bit·정적 배열·중첩 struct 멤버의 왕복, 기록할 수 없는 원소(weak), 원소 멤버의
// Required, 남는 대상이 기대 타입이 다른 멤버로 옮겨 가는 거부, 참조 교체, 할당 실패마다 객체와
// 기록이 그대로임.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignPart;
using reflection_fixture::AssignPartHolder;
using reflection_fixture::AssignTarget;

namespace edit_undo_struct_element_tests_file {

namespace {

// 할당 실패 시험이 도는 횟수의 상한이다(이 안에 모든 할당 지점을 지난다).
constexpr uint64 MaxAttempts = 400;

// AssignPartHolder 하나와 AssignTarget 셋이다. Registry의 할당은 failing을 지난다.
struct Fixture {
    Fixture() noexcept
        : failing(allocator), types(allocator), registration(types, allocator),
          registry(failing, types, {0x55535445, 1}), access(registry.OwnerAccess()) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made =
            registry.NewObject<AssignPartHolder>(access, TypeIdOf<AssignPartHolder>(), {}, {});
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

        for (const FieldSchema& field : GeneratedType<AssignPartHolder>::Schema().fields) {
            const StringView name(field.name.Data(), field.name.Size());
            parts = name == StringView("parts") ? field.id : parts;
            weakParts = name == StringView("weakParts") ? field.id : weakParts;
        }

        return !(parts == Guid{}) && !(weakParts == Guid{});
    }

    // holder의 Borrow를 쥔 채 body(object)를 부른다.
    template <class F>
    bool With(F&& body) noexcept {
        auto borrowed = registry.Resolve<AssignPartHolder>(access, holder);
        if (!borrowed) {
            return false;
        }

        auto resolved = borrowed.Value().Get();
        return resolved && body(*resolved.Value());
    }

    // 원소 하나를 더하고 모든 멤버를 채운다: on, typed t0, any(anyTarget), pair {t1, t2},
    // inner {3, t0}, twins[1] {4, t1}, needed t2.
    bool AddPart(ObjectHandle anyTarget) noexcept {
        return With([&](AssignPartHolder& object) noexcept {
            auto index = registry.AddElement(access, holder, object.parts);
            if (!index) {
                return false;
            }

            AssignPart& part = object.parts[index.Value()];
            part.on = 1;
            part.inner.n = 3;
            part.twins[1].n = 4;
            const auto set = [&](auto& field, ObjectHandle target) noexcept {
                return registry
                    .SetElementReference(access, holder, object.parts, index.Value(), field, target)
                    .IsOk();
            };
            return set(part.typed, targets[0]) && set(part.any, anyTarget) &&
                   set(part.pair[0], targets[1]) && set(part.pair[1], targets[2]) &&
                   set(part.inner.link, targets[0]) && set(part.twins[1].link, targets[1]) &&
                   set(part.needed, targets[2]);
        });
    }

    bool ClearParts() noexcept {
        return With([&](AssignPartHolder& object) noexcept {
            while (object.parts.Size() != 0) {
                if (!registry.RemoveElementAt(access, holder, object.parts,
                                              object.parts.Size() - 1)) {
                    return false;
                }
            }

            return true;
        });
    }

    usize PartCount() noexcept {
        usize count = MaxSize;
        (void)With([&](AssignPartHolder& object) noexcept {
            count = object.parts.Size();
            return true;
        });
        return count;
    }

    // 0번 원소가 AddPart(anyTarget)의 값인지다(typed만 따로 받는다).
    bool PartIs(ObjectHandle typed, ObjectHandle anyTarget) noexcept {
        return With([&](AssignPartHolder& object) noexcept {
            if (object.parts.Size() != 1) {
                return false;
            }

            const AssignPart& part = object.parts[0];
            return part.on == 1 && part.inner.n == 3 && part.twins[0].n == 0 &&
                   part.twins[1].n == 4 && part.typed.Handle() == typed &&
                   part.any.Handle() == anyTarget && part.pair[0].Handle() == targets[1] &&
                   part.pair[1].Handle() == targets[2] && part.inner.link.Handle() == typed &&
                   part.twins[0].link.Handle().IsNull() &&
                   part.twins[1].link.Handle() == targets[1] && part.needed.Handle() == targets[2];
        });
    }

    static constexpr usize TargetCount = 3;

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignPartHolder> holderRoot;
    RootRef<AssignTarget> targetRoots[TargetCount];
    ObjectHandle holder{};
    ObjectHandle targets[TargetCount] = {};
    Guid parts{};
    Guid weakParts{};
};

struct Pair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle SwapHandle(void* user, ObjectHandle handle) noexcept {
    const auto& pair = *static_cast<const Pair*>(user);
    return handle == pair.from ? pair.to : handle;
}

} // namespace

// 모든 멤버 모양의 왕복: bit·정적 배열 참조·중첩 struct와 그 정적 배열이 undo·redo로 돌아오고 간선
// 장부가 맞는다(Collect).
TEST(UndoStructElements_MemberShapesRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.AddPart(fixture.holder));
    REQUIRE(fixture.PartIs(t[0], fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.parts,
                                  record));
    CHECK(record.Shape() == UndoReferenceShape::StructArray);
    REQUIRE(fixture.ClearParts());
    const Guid fields[] = {fixture.parts};
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = ApplyUndo(fixture.registry, fixture.access, targets);
        REQUIRE(undone);
        CHECK(undone.Value().written == 1 && undone.Value().failed == 0);
        CHECK(fixture.PartIs(t[0], fixture.holder));
        REQUIRE(fixture.registry.Collect(fixture.access));
        REQUIRE(ApplyUndo(fixture.registry, fixture.access, targets));
        CHECK(fixture.PartCount() == 0);
        REQUIRE(fixture.registry.Collect(fixture.access));
    }
}

// weak 참조를 담은 원소는 기록하지 않는다(Unsupported). 그 안의 강한 참조는 참조자 찾기에서 모양
// None이다. 원소 멤버가 Required면 required다.
TEST(UndoStructElements_WeakAndRequiredMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.With([&](AssignPartHolder& object) noexcept {
        auto index = fixture.registry.AddElement(fixture.access, fixture.holder, object.weakParts);
        return index && fixture.registry
                            .SetElementReference(fixture.access, fixture.holder, object.weakParts,
                                                 index.Value(), object.weakParts[0].strong, t[0])
                            .IsOk();
    }));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    auto captured = CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                          fixture.weakParts, record);
    REQUIRE(!captured);
    CHECK(captured.Error() == ErrorCode::Unsupported);
    CHECK(record.IsEmpty());

    Array<StrongReferenceField> found(fixture.allocator);
    const ObjectHandle first[] = {t[0]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].shape == UndoReferenceShape::None && found[0].edgeCount == 1);

    // t0은 Required가 아닌 멤버(typed·inner.link)만, t2는 needed(Required)도 가리킨다.
    REQUIRE(fixture.AddPart(ObjectHandle{}));
    found.Clear();
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].shape == UndoReferenceShape::StructArray && found[0].edgeCount == 2);
    CHECK(!found[0].required);
    found.Clear();
    const ObjectHandle last[] = {t[2]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, last, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].edgeCount == 2 && found[0].required);
}

// 지금 배열이 any(Object)로 쥔 대상이 기대 타입이 다른 typed(AssignTarget)로 옮겨 가면
// TypeMismatch다: 그대로 남는 대상으로 세어지더라도 타입은 본다. 객체와 기록은 그대로다.
TEST(UndoStructElements_HeldTargetNeedsMemberType) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.AddPart(fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder, fixture.parts,
                                  record));
    // 기록: typed·inner.link가 holder, any는 null이다(holder는 지금 배열에 한 번 있다).
    Pair cut{fixture.holder, ObjectHandle{}};
    REQUIRE(record.ReplaceTargets(&SwapHandle, &cut) == 1);
    Pair wrong{t[0], fixture.holder};
    REQUIRE(record.ReplaceTargets(&SwapHandle, &wrong) == 2);
    const Guid fields[] = {fixture.parts};
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    auto refused = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(refused.Value().firstError == ErrorCode::TypeMismatch);
    CHECK(fixture.PartIs(t[0], fixture.holder));

    // 되돌려 놓으면 같은 기록이 적용된다.
    Pair back{fixture.holder, t[0]};
    REQUIRE(record.ReplaceTargets(&SwapHandle, &back) == 2);
    auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 0);
    CHECK(fixture.PartIs(t[0], ObjectHandle{}));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 참조 교체가 원소 안(중첩·정적 배열 포함) 참조를 바꾸고 나머지 멤버는 그대로 둔다.
TEST(UndoStructElements_ReplaceReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.AddPart(fixture.holder));
    auto fresh =
        fixture.registry.NewObject<AssignTarget>(fixture.access, TypeIdOf<AssignTarget>(), {}, {});
    REQUIRE(fresh);
    const ObjectReplacement pairs[] = {{t[0], fresh.Value().Handle()}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.fields == 1 && outcome.handles == 2);
    CHECK(fixture.PartIs(fresh.Value().Handle(), fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 할당 실패: 기록은 실패마다 빈 기록이고, 적용은 실패마다 객체와 기록이 그대로다. 실패가 없어지는
// 회차에 성공한다(모든 할당 지점을 지났다).
TEST(UndoStructElements_AllocationFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.AddPart(fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto captured = CaptureUndoReferences(fixture.registry, fixture.access, fixture.holder,
                                              fixture.parts, record);
        fixture.failing.DisableFailure();
        if (captured) {
            break;
        }

        CHECK(captured.Error() == ErrorCode::OutOfMemory);
        REQUIRE(record.IsEmpty());
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    REQUIRE(fixture.ClearParts());
    const Guid fields[] = {fixture.parts};
    UndoReferenceValue* const boxes[] = {&record};
    const UndoTarget targets[] = {{fixture.holder, {}, {}, fields, boxes}};
    for (attempt = 1; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto applied = ApplyUndo(fixture.registry, fixture.access, targets);
        fixture.failing.DisableFailure();
        if (applied && applied.Value().failed == 0) {
            break;
        }

        REQUIRE(fixture.PartCount() == 0);
        Array<ObjectHandle> handles(fixture.allocator);
        REQUIRE(record.AppendHandles(handles));
        REQUIRE(handles.Size() == 8);
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    CHECK(fixture.PartIs(t[0], fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

} // namespace edit_undo_struct_element_tests_file

#endif
