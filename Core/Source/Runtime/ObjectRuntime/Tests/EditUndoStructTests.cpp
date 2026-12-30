#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/EditObjects.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 강한 참조를 담은 struct 필드 하나의 undo 기록 시험이다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.11절 ST4c3a3): 모든 멤버 모양의 왕복, 기록할 수 없는 struct,
// 그대로 남는 죽은 대상과 새로 들어오는 죽은 대상, 기대 타입 거부, 참조자 찾기와 교체, 다시 묶기,
// 기록하지 않는 멤버·ReadOnly 필드·다른 Registry의 기록, 할당 실패마다 객체와 기록이 그대로임,
// Interactive 편집의 시작 내용(Docs/Design/ChangeNotification.ko.md 개정 29).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using reflection_fixture::AssignLink;
using reflection_fixture::AssignPart;
using reflection_fixture::AssignPartHolder;
using reflection_fixture::AssignTarget;
using reflection_fixture::AssignWeakPart;

namespace edit_undo_struct_tests_file {

namespace {

// 할당 실패 시험이 도는 횟수의 상한이다(이 안에 모든 할당 지점을 지난다).
constexpr uint64 MaxAttempts = 200;

// Fill이 채우는 AssignPart의 handle 수다(typed, any, pair 둘, inner, twins 둘, needed).
constexpr usize PartHandleCount = 8;

// AssignPartHolder 하나와 AssignTarget 셋이다. 타입을 하나씩 등록해 revision을 바꿀 수 있다.
struct Fixture {
    Fixture() noexcept
        : failing(allocator), types(allocator), registry(failing, types, {0x55535354, 1}),
          access(registry.OwnerAccess()) {
    }

    bool Start() noexcept {
        auto targetType = GeneratedType<AssignTarget>::Register(types);
        auto linkType = GeneratedType<AssignLink>::Register(types);
        auto partType = GeneratedType<AssignPart>::Register(types);
        auto weakType = GeneratedType<AssignWeakPart>::Register(types);
        auto holderType = GeneratedType<AssignPartHolder>::Register(types);
        if (!targetType || !linkType || !partType || !weakType || !holderType) {
            return false;
        }

        partToken = partType.Value();
        holderToken = holderType.Value();
        holder = MakeHolder(holderRoots[0]);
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
            solo = name == StringView("solo") ? field.id : solo;
            weakSolo = name == StringView("weakSolo") ? field.id : weakSolo;
            sealed = name == StringView("sealed") ? field.id : sealed;
        }

        return !holder.IsNull() && !(solo == Guid{}) && !(weakSolo == Guid{}) &&
               !(sealed == Guid{});
    }

    ObjectHandle MakeHolder(RootRef<AssignPartHolder>& root) noexcept {
        auto made =
            registry.NewObject<AssignPartHolder>(access, TypeIdOf<AssignPartHolder>(), {}, {});
        if (!made) {
            return ObjectHandle{};
        }

        root = Move(made.Value());
        return root.Handle();
    }

    // owner의 Borrow를 쥔 채 body(object)를 부른다.
    template <class F>
    bool With(ObjectHandle owner, F&& body) noexcept {
        auto borrowed = registry.Resolve<AssignPartHolder>(access, owner);
        if (!borrowed) {
            return false;
        }

        auto resolved = borrowed.Value().Get();
        return resolved && body(*resolved.Value());
    }

    // solo의 모든 멤버를 채운다: on, typed·inner.link에 typed, any, pair {t1, t2}, inner.n 3,
    // twins[1] {4, t1}, needed t2.
    bool Fill(ObjectHandle typed, ObjectHandle any) noexcept {
        return With(holder, [&](AssignPartHolder& object) noexcept {
            AssignPart& part = object.solo;
            part.on = 1;
            part.inner.n = 3;
            part.twins[1].n = 4;
            const auto set = [&](auto& field, ObjectHandle target) noexcept {
                return registry.SetReference(access, holder, field, target).IsOk();
            };
            return set(part.typed, typed) && set(part.any, any) && set(part.pair[0], targets[1]) &&
                   set(part.pair[1], targets[2]) && set(part.inner.link, typed) &&
                   set(part.twins[1].link, targets[1]) && set(part.needed, targets[2]);
        });
    }

    // solo를 기본값으로 되돌린다.
    bool Clear() noexcept {
        return With(holder, [&](AssignPartHolder& object) noexcept {
            AssignPart& part = object.solo;
            part.on = 0;
            part.inner.n = 0;
            part.twins[1].n = 0;
            const auto clear = [&](auto& field) noexcept {
                return registry.SetReference(access, holder, field, ObjectHandle{}).IsOk();
            };
            return clear(part.typed) && clear(part.any) && clear(part.pair[0]) &&
                   clear(part.pair[1]) && clear(part.inner.link) && clear(part.twins[1].link) &&
                   clear(part.needed);
        });
    }

    // owner의 solo가 Fill(typed, any)의 값인지다.
    bool SoloIs(ObjectHandle owner, ObjectHandle typed, ObjectHandle any) noexcept {
        return With(owner, [&](AssignPartHolder& object) noexcept {
            const AssignPart& part = object.solo;
            return part.on == 1 && part.inner.n == 3 && part.twins[0].n == 0 &&
                   part.twins[1].n == 4 && part.typed.Handle() == typed &&
                   part.any.Handle() == any && part.pair[0].Handle() == targets[1] &&
                   part.pair[1].Handle() == targets[2] && part.inner.link.Handle() == typed &&
                   part.twins[0].link.Handle().IsNull() &&
                   part.twins[1].link.Handle() == targets[1] && part.needed.Handle() == targets[2];
        });
    }

    bool SoloIsDefault() noexcept {
        return With(holder, [](AssignPartHolder& object) noexcept {
            const AssignPart& part = object.solo;
            return part.on == 0 && part.inner.n == 0 && part.twins[1].n == 0 &&
                   part.typed.Handle().IsNull() && part.any.Handle().IsNull() &&
                   part.pair[0].Handle().IsNull() && part.pair[1].Handle().IsNull() &&
                   part.inner.link.Handle().IsNull() && part.twins[1].link.Handle().IsNull() &&
                   part.needed.Handle().IsNull();
        });
    }

    Result<EditOutcome> Apply(ObjectHandle owner, UndoReferenceValue& record) noexcept {
        const Guid fields[] = {record.FieldId()};
        UndoReferenceValue* const boxes[] = {&record};
        const UndoTarget target[] = {{owner, {}, {}, fields, boxes}};
        return ApplyUndo(registry, access, target);
    }

    Result<void> Capture(Guid field, UndoReferenceValue& out) noexcept {
        return CaptureUndoReferences(registry, access, holder, field, out);
    }

    // AssignPartHolder를 새 revision으로 등록한다(revisePart면 AssignPart 등록도 새것이다).
    bool Revise(bool revisePart) noexcept {
        if (revisePart) {
            auto part = types.RegisterRevision(partToken, GeneratedType<AssignPart>::Schema(),
                                               GeneratedType<AssignPart>::Ops());
            if (!part) {
                return false;
            }

            partToken = part.Value();
        }

        auto next = types.RegisterRevision(holderToken, GeneratedType<AssignPartHolder>::Schema(),
                                           GeneratedType<AssignPartHolder>::Ops());
        if (!next) {
            return false;
        }

        holderToken = next.Value();
        return true;
    }

    static constexpr usize TargetCount = 3;

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignPartHolder> holderRoots[2];
    RootRef<AssignTarget> targetRoots[TargetCount];
    TypeRegistrationToken partToken{};
    TypeRegistrationToken holderToken{};
    ObjectHandle holder{};
    ObjectHandle targets[TargetCount] = {};
    Guid solo{};
    Guid weakSolo{};
    Guid sealed{};
};

// 쓰기 콜백 문맥이다: solo.inner.n을 value로 경로 쓰기한다.
struct SoloWrite {
    Fixture& fixture;
    PropertyPath path;
    int64 value = 0;
};

EditWrite WriteSolo(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<SoloWrite*>(user);
    FieldValue value(write.fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = write.value;
    if (auto written =
            PathWrite(write.fixture.registry, write.fixture.access, object, write.path, value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

struct Pair {
    ObjectHandle from;
    ObjectHandle to;
};

ObjectHandle SwapHandle(void* user, ObjectHandle handle) noexcept {
    const auto& pair = *static_cast<const Pair*>(user);
    return handle == pair.from ? pair.to : handle;
}

bool IsDead(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

} // namespace

// 모든 멤버 모양이 undo·redo로 돌아오고 간선 장부가 맞는다(Collect). 값만 바뀐 적용도 변경 표지를
// 올린다.
TEST(UndoStruct_MemberShapesRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, record));
    CHECK(record.Shape() == UndoReferenceShape::Struct && record.FieldId() == fixture.solo);
    CHECK(record.Handles().IsEmpty());
    Array<ObjectHandle> handles(fixture.allocator);
    REQUIRE(record.AppendHandles(handles));
    CHECK(handles.Size() == PartHandleCount);
    REQUIRE(fixture.Clear());
    for (uint32 round = 0; round < 2; ++round) {
        auto undone = fixture.Apply(fixture.holder, record);
        REQUIRE(undone);
        CHECK(undone.Value().written == 1 && undone.Value().failed == 0);
        CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
        REQUIRE(fixture.registry.Collect(fixture.access));
        REQUIRE(fixture.Apply(fixture.holder, record));
        CHECK(fixture.SoloIsDefault());
        REQUIRE(fixture.registry.Collect(fixture.access));
    }

    // 참조는 그대로이고 bit 멤버만 다르다.
    REQUIRE(fixture.Apply(fixture.holder, record));
    UndoReferenceValue bits(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, bits));
    REQUIRE(fixture.With(fixture.holder, [](AssignPartHolder& object) noexcept {
        object.solo.on = 0;
        return true;
    }));
    auto before = fixture.registry.MutationStamp(fixture.access, fixture.holder);
    REQUIRE(before);
    REQUIRE(fixture.Apply(fixture.holder, bits));
    auto after = fixture.registry.MutationStamp(fixture.access, fixture.holder);
    REQUIRE(after);
    CHECK(after.Value() != before.Value());
    CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
}

// 스키마에 없는 멤버(ROCKS_NATIVE)는 기록하지 않는다: 적용 뒤에도 살아 있는 값이 남는다. ReadOnly
// struct 필드도 되돌린다(되쓰기는 ReadOnly를 막지 않는다).
TEST(UndoStruct_NativeMemberAndReadOnlyField) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], ObjectHandle{}));
    REQUIRE(fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
        object.solo.cached = 5;
        object.sealed.n = 6;
        return fixture.registry
            .SetReference(fixture.access, fixture.holder, object.sealed.link, t[1])
            .IsOk();
    }));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    UndoReferenceValue sealed(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, record));
    REQUIRE(fixture.Capture(fixture.sealed, sealed));
    REQUIRE(fixture.Clear());
    REQUIRE(fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
        object.solo.cached = 8;
        object.sealed.n = 0;
        return fixture.registry
            .SetReference(fixture.access, fixture.holder, object.sealed.link, ObjectHandle{})
            .IsOk();
    }));
    REQUIRE(fixture.Apply(fixture.holder, record));
    auto applied = fixture.Apply(fixture.holder, sealed);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 0);
    CHECK(fixture.SoloIs(fixture.holder, t[0], ObjectHandle{}));
    CHECK(fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
        return object.solo.cached == 8 && object.sealed.n == 6 &&
               object.sealed.link.Handle() == t[1];
    }));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 다른 Registry에서 만든 기록은 InvalidArgument이고 객체는 그대로다(값 멤버의 버퍼가 다른
// allocator의 것이다).
TEST(UndoStruct_OtherRegistryRecordIsRefused) {
    Fixture source;
    Fixture fixture;
    REQUIRE(source.Start() && fixture.Start());
    REQUIRE(source.Fill(source.targets[0], ObjectHandle{}));
    UndoReferenceValue record(source.registry.ObjectAllocator());
    REQUIRE(source.Capture(source.solo, record));
    auto refused = fixture.Apply(fixture.holder, record);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(refused.Value().firstError == ErrorCode::InvalidArgument);
    CHECK(fixture.SoloIsDefault());
}

// weak 참조를 담은 struct는 기록하지 않는다(Unsupported). 그 안의 강한 참조는 참조자 찾기에서 모양
// None이다. 기록할 수 있는 struct는 모양 Struct이고 대상을 가리키는 멤버가 Required면 required다.
TEST(UndoStruct_WeakAndReferrers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
        return fixture.registry
            .SetReference(fixture.access, fixture.holder, object.weakSolo.strong, t[0])
            .IsOk();
    }));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    auto captured = fixture.Capture(fixture.weakSolo, record);
    REQUIRE(!captured);
    CHECK(captured.Error() == ErrorCode::Unsupported);
    CHECK(record.IsEmpty());

    REQUIRE(fixture.Fill(t[0], ObjectHandle{}));
    Array<StrongReferenceField> found(fixture.allocator);
    const ObjectHandle first[] = {t[0]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, first, found));
    REQUIRE(found.Size() == 2);
    CHECK(found[0].field == fixture.solo && found[0].shape == UndoReferenceShape::Struct);
    CHECK(found[0].edgeCount == 2 && !found[0].required);
    CHECK(found[1].shape == UndoReferenceShape::None && found[1].edgeCount == 1);

    found.Clear();
    const ObjectHandle last[] = {t[2]};
    REQUIRE(CollectStrongReferrers(fixture.registry, fixture.access, last, found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0].edgeCount == 2 && found[0].required);
}

// 죽은 대상: 같은 자리에 그대로 남으면 다른 멤버의 적용을 막지 않는다. 기록에서 새로 들어오면 그
// 객체의 실패이고 객체와 기록은 그대로다.
TEST(UndoStruct_DeadTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], ObjectHandle{}));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, record));
    REQUIRE(fixture.With(fixture.holder, [](AssignPartHolder& object) noexcept {
        object.solo.inner.n = 7;
        return true;
    }));
    fixture.targetRoots[1] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Discard(fixture.access, t[1]));
    auto kept = fixture.Apply(fixture.holder, record);
    REQUIRE(kept);
    CHECK(kept.Value().written == 1 && kept.Value().failed == 0);
    CHECK(fixture.SoloIs(fixture.holder, t[0], ObjectHandle{}));

    // 이제 기록은 inner.n 7이다. t1을 쥔 자리를 비우면 기록의 t1은 새로 들어오는 죽은 대상이다.
    REQUIRE(fixture.Clear());
    auto refused = fixture.Apply(fixture.holder, record);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(IsDead(refused.Value().firstError));
    CHECK(fixture.SoloIsDefault());
    Array<ObjectHandle> handles(fixture.allocator);
    REQUIRE(record.AppendHandles(handles));
    usize dead = 0;
    for (const ObjectHandle handle : handles) {
        dead += handle == t[1] ? 1 : 0;
    }

    CHECK(dead == 2);
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 새 대상이 멤버의 기대 타입이 아니면 TypeMismatch이고 객체와 기록은 그대로다.
TEST(UndoStruct_NewTargetNeedsMemberType) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, record));
    Pair wrong{t[0], fixture.holder};
    REQUIRE(record.ReplaceTargets(&SwapHandle, &wrong) == 2);
    auto refused = fixture.Apply(fixture.holder, record);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().failed == 1);
    CHECK(refused.Value().firstError == ErrorCode::TypeMismatch);
    CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));

    // any(Object)까지 셋이 holder다. 모두 t0으로 돌리면 적용된다.
    Pair back{fixture.holder, t[0]};
    REQUIRE(record.ReplaceTargets(&SwapHandle, &back) == 3);
    auto applied = fixture.Apply(fixture.holder, record);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1 && applied.Value().failed == 0);
    CHECK(fixture.SoloIs(fixture.holder, t[0], t[0]));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 참조 교체가 struct 안 참조를 바꾸고 나머지 멤버는 그대로 둔다. 기록할 수 없는 struct가 대상을
// 쥐고 있으면 아무것도 바꾸지 않고 Unsupported다.
TEST(UndoStruct_ReplaceReferences) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], fixture.holder));
    auto fresh =
        fixture.registry.NewObject<AssignTarget>(fixture.access, TypeIdOf<AssignTarget>(), {}, {});
    REQUIRE(fresh);
    const ObjectHandle next = fresh.Value().Handle();
    const ObjectReplacement pairs[] = {{t[0], next}};
    ReferenceReplaceOutcome outcome;
    REQUIRE(ReplaceReferences(fixture.registry, fixture.access, pairs, nullptr, nullptr, outcome));
    CHECK(outcome.owners == 1 && outcome.fields == 1 && outcome.handles == 2);
    CHECK(fixture.SoloIs(fixture.holder, next, fixture.holder));

    REQUIRE(fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
        return fixture.registry
            .SetReference(fixture.access, fixture.holder, object.weakSolo.strong, next)
            .IsOk();
    }));
    const ObjectReplacement again[] = {{next, t[0]}};
    auto refused =
        ReplaceReferences(fixture.registry, fixture.access, again, nullptr, nullptr, outcome);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
    CHECK(fixture.SoloIs(fixture.holder, next, fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 다시 묶기: 클래스만 새 revision이면 새 객체에 적용할 수 있고, struct 등록이 바뀌었으면(배치가
// 다를 수 있다) TypeMismatch다. 묶지 않은 기록을 새 객체에 적용해도 배치가 다르면 거부한다.
TEST(UndoStruct_RebindToRevision) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], ObjectHandle{}));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, record));
    REQUIRE(fixture.Revise(false));
    const ObjectHandle same = fixture.MakeHolder(fixture.holderRoots[1]);
    REQUIRE(!same.IsNull());
    REQUIRE(RebindUndoReferences(fixture.registry, fixture.access, same, record));
    auto applied = fixture.Apply(same, record);
    REQUIRE(applied);
    CHECK(applied.Value().written == 1);
    CHECK(fixture.SoloIs(same, t[0], ObjectHandle{}));

    UndoReferenceValue stale(fixture.registry.ObjectAllocator());
    REQUIRE(fixture.Capture(fixture.solo, stale));
    REQUIRE(fixture.Revise(true));
    const ObjectHandle other = fixture.MakeHolder(fixture.holderRoots[1]);
    REQUIRE(!other.IsNull());
    auto rebound = RebindUndoReferences(fixture.registry, fixture.access, other, stale);
    REQUIRE(!rebound);
    CHECK(rebound.Error() == ErrorCode::TypeMismatch);
    auto refused = fixture.Apply(other, stale);
    REQUIRE(refused);
    CHECK(refused.Value().written == 0 && refused.Value().firstError == ErrorCode::TypeMismatch);
    CHECK(fixture.SoloIs(fixture.holder, t[0], ObjectHandle{}));
}

// 할당 실패: 기록은 실패마다 빈 기록이고, 적용은 실패마다 객체와 기록이 그대로다. 실패가 없어지는
// 회차에 성공한다(모든 할당 지점을 지났다).
TEST(UndoStruct_AllocationFailures) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], fixture.holder));
    UndoReferenceValue record(fixture.registry.ObjectAllocator());
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto captured = fixture.Capture(fixture.solo, record);
        fixture.failing.DisableFailure();
        if (captured) {
            break;
        }

        CHECK(captured.Error() == ErrorCode::OutOfMemory);
        REQUIRE(record.IsEmpty());
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    // 기록이 든 참조다(차례는 스키마의 필드 id 순서 — 실패한 적용이 바꾸지 않는지만 본다).
    Array<ObjectHandle> recorded(fixture.allocator);
    REQUIRE(record.AppendHandles(recorded) && recorded.Size() == PartHandleCount);
    REQUIRE(fixture.Clear());
    for (attempt = 1; attempt <= MaxAttempts; ++attempt) {
        fixture.failing.FailOnAttempt(attempt);
        auto applied = fixture.Apply(fixture.holder, record);
        fixture.failing.DisableFailure();
        if (applied && applied.Value().failed == 0) {
            break;
        }

        REQUIRE(fixture.SoloIsDefault());
        Array<ObjectHandle> handles(fixture.allocator);
        REQUIRE(record.AppendHandles(handles));
        REQUIRE(handles.Size() == recorded.Size());
        for (usize index = 0; index < handles.Size(); ++index) {
            REQUIRE(handles[index] == recorded[index]);
        }
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 참조를 담은 struct의 값 멤버를 끈다(지형 spline 연결의 접선 길이): Commit은 쓴 값을 두고 참조는
// 그대로이며, Cancel은 그사이 바뀐 참조까지 시작 내용으로 되돌린다. Cancel의 준비가 메모리를 얻지
// 못하면 아무것도 바꾸지 않고 실패를 알린다. weak 참조도 담은 struct는 시작 내용을 둘 수 없어
// Begin이 Unsupported다.
TEST(UndoStruct_InteractiveValueMember) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle* t = fixture.targets;
    REQUIRE(fixture.Fill(t[0], fixture.holder));
    auto lease = fixture.types.Acquire(TypeIdOf<AssignPartHolder>());
    REQUIRE(lease);
    PropertyPathBuffer countPath;
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("solo.inner.n"), countPath));
    PropertyPathBuffer weakPath;
    REQUIRE(ParsePropertyPath(lease.Value(), StringView("weakSolo"), weakPath));
    const ObjectHandle objects[] = {fixture.holder};
    const EditItem items[] = {{countPath.View(), EditChangeKind::Committed}};
    const EditRequest request{objects, items, EditOrigin::User};
    SoloWrite write{fixture, countPath.View(), 7};
    const auto count = [&fixture]() noexcept {
        int32 value = 0;
        (void)fixture.With(fixture.holder, [&value](AssignPartHolder& object) noexcept {
            value = object.solo.inner.n;
            return true;
        });
        return value;
    };
    const auto retarget = [&fixture](ObjectHandle target) noexcept {
        return fixture.With(fixture.holder, [&](AssignPartHolder& object) noexcept {
            return fixture.registry
                .SetReference(fixture.access, fixture.holder, object.solo.typed, target)
                .IsOk();
        });
    };

    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access, request);
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WriteSolo, &write));
        CHECK(count() == 7);
        REQUIRE(retarget(t[1]));
        REQUIRE(edit.Cancel());
        CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
        REQUIRE(fixture.registry.Collect(fixture.access));
    }

    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access, request);
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Commit(&WriteSolo, &write));
        CHECK(count() == 7);
        write.value = 3;
        REQUIRE(WriteSolo(&write, fixture.holder, 0).state == EditWriteState::Written);
        CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
    }

    write.value = 7;
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access, request);
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        REQUIRE(edit.Update(&WriteSolo, &write));
        REQUIRE(retarget(t[1]));
        fixture.failing.FailOnAttempt(attempt);
        auto cancelled = edit.Cancel();
        fixture.failing.DisableFailure();
        if (cancelled) {
            break;
        }

        CHECK(cancelled.Error() == ErrorCode::OutOfMemory);
        CHECK(count() == 7);
        write.value = 3;
        REQUIRE(WriteSolo(&write, fixture.holder, 0).state == EditWriteState::Written);
        REQUIRE(retarget(t[0]));
        write.value = 7;
    }

    CHECK(attempt > 1 && attempt <= MaxAttempts);
    CHECK(fixture.SoloIs(fixture.holder, t[0], fixture.holder));
    REQUIRE(fixture.registry.Collect(fixture.access));

    const EditItem weak[] = {{weakPath.View(), EditChangeKind::Committed}};
    auto refused = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                          EditRequest{objects, weak, EditOrigin::User});
    CHECK(!refused && refused.Error() == ErrorCode::Unsupported);
}

} // namespace edit_undo_struct_tests_file

#endif
