#include <Object/FieldNotifications.h>
#include "WeakObjectRefGraphTestSupport.h"

// 로드 복원 쓰기(PathRestoreWeakReference) 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md
// 14.8절): ReadOnly weak 필드도 쓰고, setter·Apply를 부르지 않으며 변경 통지를 내지 않고(같은
// 자리의 PathWrite는 setter·Apply·통지를 낸다), struct 멤버·배열 원소 자리도 쓰며, weak 자리가
// 아니거나 대상이 기대 타입이 아니거나 죽었거나 다른 Registry의 객체면 PathWrite와 같은 오류로
// 실패하고 값을 바꾸지 않는다. 쓰기 검사(PathCheckRestoreWeakReference)는 같은 판정을 하고 쓰지
// 않으며, 묶음 게시 구간 안의 복원 쓰기는 Busy다.
using namespace rocks;
namespace weak_object_ref_restore_tests_file {

using namespace rocks::test::weak;
using reflection_fixture::WeakRestoreHolder;

namespace {

constexpr uint32 MaxChanges = 16;

// 받은 변경 통지의 필드 ID 기록이다.
struct ChangeLog {
    Guid ids[MaxChanges]{};
    uint32 count = 0;

    void Add(Guid id) noexcept {
        REQUIRE(count < MaxChanges);
        ids[count++] = id;
    }
};

// path의 weak 값이다(읽지 못하거나 weak가 아니면 시험 중단).
ObjectHandle ReadWeak(ObjectRegistry& objects, ObjectHandle holder, PropertyPath path) noexcept {
    FieldValue value(objects.ObjectAllocator());
    if (!PathRead(objects, objects.OwnerAccess(), holder, path, value) ||
        value.kind != ValueKind::WeakObjectReference) {
        platform::Fatal("weak field read failed");
    }

    return value.reference;
}

// holder의 Apply 호출 수다(해석하지 못하면 시험 중단).
uint32 ApplyCalls(ObjectRegistry& objects, ObjectHandle holder) noexcept {
    auto borrowed = objects.Resolve<WeakRestoreHolder>(objects.OwnerAccess(), holder);
    if (!borrowed) {
        platform::Fatal("holder resolve failed");
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        platform::Fatal("holder borrow failed");
    }

    return value.Value()->applyCalls;
}

} // namespace

// ReadOnly weak 필드는 PathWrite가 거부하지만 복원 쓰기는 쓴다. setter·Apply가 있는 Notify weak
// 필드는 복원 쓰기가 setter·Apply·통지 없이 쓰고, 같은 자리의 PathWrite는 Apply와 통지를 한 번씩
// 낸다. null 복원은 값을 비운다.
TEST(WeakObjectRefRestore_SkipsReadOnlySetterAndNotification) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x575252, 1});
        const auto access = objects.OwnerAccess();
        {
            auto lease = types.Acquire(TypeIdOf<WeakRestoreHolder>());
            REQUIRE(lease);
            RootRef<WeakRestoreHolder> holder = New<WeakRestoreHolder>(objects);
            RootRef<WeakHolder> door = New<WeakHolder>(objects);
            RootRef<WeakHolder> gate = New<WeakHolder>(objects);
            const ObjectHandle handle = holder.Handle();
            ChangeLog changes;
            REQUIRE(objects.TrySubscribeAll(
                access, handle,
                FieldChangeDelegate::CreateLambda(
                    [&changes](ObjectHandle, Guid id) noexcept { changes.Add(id); })));

            PropertyPathBuffer locked;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("locked"), locked));
            CHECK(ErrorOf(PathWrite(objects, access, handle, locked.View(),
                                    WeakValue(allocator, door.Handle()))) ==
                  ErrorCode::Unsupported);
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, locked.View(), door.Handle()));
            CHECK(ReadWeak(objects, handle, locked.View()) == door.Handle());

            PropertyPathBuffer watched;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("watched"), watched));
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, watched.View(), door.Handle()));
            CHECK(ReadWeak(objects, handle, watched.View()) == door.Handle());
            CHECK(ApplyCalls(objects, handle) == 0);
            CHECK(changes.count == 0);

            REQUIRE(PathWrite(objects, access, handle, watched.View(),
                              WeakValue(allocator, gate.Handle())));
            CHECK(ApplyCalls(objects, handle) == 1);
            CHECK(changes.count == 1);

            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, watched.View(), ObjectHandle{}));
            CHECK(ReadWeak(objects, handle, watched.View()) == ObjectHandle{});
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, locked.View(), ObjectHandle{}));
            CHECK(ReadWeak(objects, handle, locked.View()) == ObjectHandle{});
            CHECK(ApplyCalls(objects, handle) == 1);
            CHECK(changes.count == 1);
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// path의 Guid 값이다(읽지 못하면 시험 중단).
Guid ReadGuidAt(ObjectRegistry& objects, ObjectHandle holder, PropertyPath path) noexcept {
    FieldValue value(objects.ObjectAllocator());
    if (!PathRead(objects, objects.OwnerAccess(), holder, path, value) ||
        value.kind != ValueKind::Guid) {
        platform::Fatal("guid field read failed");
    }

    return value.guid;
}

FieldValue GuidValue(Allocator& allocator, Guid guid) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Guid;
    value.guid = guid;
    return value;
}

// 값 복원 쓰기(PathRestoreValue — 14.9절): ReadOnly Guid 필드·ReadOnly 배열 원소는 PathWrite가
// 거부하지만 복원 쓰기는 쓴다. setter·Apply가 있는 Notify 필드는 Apply·통지 없이 쓴다. 참조·묶음
// 값은 InvalidArgument, 자리와 다른 값 종류는 TypeMismatch이고 값은 그대로다.
TEST(PathRestoreValue_WritesReadOnlyWithoutNotify) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x575252, 9});
        const auto access = objects.OwnerAccess();
        {
            auto lease = types.Acquire(TypeIdOf<WeakRestoreHolder>());
            REQUIRE(lease);
            RootRef<WeakRestoreHolder> holder = New<WeakRestoreHolder>(objects);
            RootRef<WeakHolder> door = New<WeakHolder>(objects);
            const ObjectHandle handle = holder.Handle();
            ChangeLog changes;
            REQUIRE(objects.TrySubscribeAll(
                access, handle,
                FieldChangeDelegate::CreateLambda(
                    [&changes](ObjectHandle, Guid id) noexcept { changes.Add(id); })));
            const Guid first{0x1d, 1};
            const Guid second{0x1d, 2};

            PropertyPathBuffer locked;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("lockedId"), locked));
            CHECK(ErrorOf(PathWrite(objects, access, handle, locked.View(),
                                    GuidValue(allocator, first))) == ErrorCode::Unsupported);
            REQUIRE(PathRestoreValue(objects, access, handle, locked.View(),
                                     GuidValue(allocator, first)));
            CHECK(ReadGuidAt(objects, handle, locked.View()) == first);

            {
                auto borrowed = objects.ResolveForWrite<WeakRestoreHolder>(access, handle);
                REQUIRE(borrowed);
                auto value = borrowed.Value().Get();
                REQUIRE(value);
                REQUIRE(value.Value()->lockedIds.TryPushBack(Guid{}));
            }

            PropertyPathBuffer element;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("lockedIds[0]"), element));
            CHECK(ErrorOf(PathWrite(objects, access, handle, element.View(),
                                    GuidValue(allocator, second))) == ErrorCode::Unsupported);
            REQUIRE(PathRestoreValue(objects, access, handle, element.View(),
                                     GuidValue(allocator, second)));
            CHECK(ReadGuidAt(objects, handle, element.View()) == second);

            PropertyPathBuffer watched;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("watchedId"), watched));
            REQUIRE(PathRestoreValue(objects, access, handle, watched.View(),
                                     GuidValue(allocator, first)));
            CHECK(ReadGuidAt(objects, handle, watched.View()) == first);
            CHECK(ApplyCalls(objects, handle) == 0);
            CHECK(changes.count == 0);
            REQUIRE(
                PathWrite(objects, access, handle, watched.View(), GuidValue(allocator, second)));
            CHECK(ApplyCalls(objects, handle) == 1);
            CHECK(changes.count == 1);

            // 참조 값(weak·강한)과 묶음 값은 받지 않는다.
            CHECK(ErrorOf(PathRestoreValue(objects, access, handle, locked.View(),
                                           WeakValue(allocator, door.Handle()))) ==
                  ErrorCode::InvalidArgument);
            FieldValue strong(allocator);
            strong.kind = ValueKind::ObjectReference;
            strong.reference = door.Handle();
            CHECK(ErrorOf(PathRestoreValue(objects, access, handle, locked.View(), strong)) ==
                  ErrorCode::InvalidArgument);
            FieldValue aggregate(allocator);
            aggregate.kind = ValueKind::Struct;
            CHECK(ErrorOf(PathRestoreValue(objects, access, handle, locked.View(), aggregate)) ==
                  ErrorCode::InvalidArgument);

            // 자리와 다른 값 종류는 PathWrite와 같은 TypeMismatch이고 값은 그대로다.
            FieldValue number(allocator);
            number.kind = ValueKind::UInt32;
            number.unsignedInteger = 3;
            CHECK(ErrorOf(PathRestoreValue(objects, access, handle, locked.View(), number)) ==
                  ErrorCode::TypeMismatch);
            CHECK(ReadGuidAt(objects, handle, locked.View()) == first);
            CHECK(ApplyCalls(objects, handle) == 1);
            CHECK(changes.count == 1);
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 배열 원소 struct의 weak 멤버 자리도 쓴다. 없는 원소는 InvalidArgument(IndexOutOfRange)다.
TEST(WeakObjectRefRestore_WritesArrayElementMember) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x575252, 2});
        const auto access = objects.OwnerAccess();
        {
            auto lease = types.Acquire(TypeIdOf<WeakRestoreHolder>());
            REQUIRE(lease);
            RootRef<WeakRestoreHolder> holder = New<WeakRestoreHolder>(objects);
            RootRef<WeakHolder> door = New<WeakHolder>(objects);
            const ObjectHandle handle = holder.Handle();

            PropertyPathBuffer element;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("links[0]"), element));
            REQUIRE(PathInsertElement(objects, access, handle, element.View(), nullptr));
            PropertyPathBuffer member;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("links[0].target"), member));
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, member.View(), door.Handle()));
            CHECK(ReadWeak(objects, handle, member.View()) == door.Handle());

            PropertyPathBuffer missing;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("links[1].target"), missing));
            PropertyPathFailure failure;
            CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, missing.View(),
                                                   door.Handle(), &failure)) ==
                  ErrorCode::InvalidArgument);
            CHECK(failure.reason == PropertyPathError::IndexOutOfRange);
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// weak가 아닌 자리는 TypeMismatch, 기대 타입이 아닌 대상 TypeMismatch, 파괴 요청한 대상 Destroyed,
// 다른 Registry의 객체 WrongContext로 실패하고 값은 그대로다.
TEST(WeakObjectRefRestore_RejectsLikePathWrite) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x575252, 3});
        ObjectRegistry foreign(allocator, types, {0x575252, 4});
        const auto access = objects.OwnerAccess();
        {
            auto lease = types.Acquire(TypeIdOf<WeakRestoreHolder>());
            REQUIRE(lease);
            RootRef<WeakRestoreHolder> holder = New<WeakRestoreHolder>(objects);
            RootRef<WeakHolder> door = New<WeakHolder>(objects);
            RootRef<WeakOther> other = New<WeakOther>(objects);
            RootRef<WeakHolder> doomed = New<WeakHolder>(objects);
            RootRef<WeakHolder> stranger = New<WeakHolder>(foreign);
            REQUIRE(objects.RequestDestroy(access, doomed.Handle()));
            const ObjectHandle handle = holder.Handle();

            PropertyPathBuffer count;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("count"), count));
            CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, count.View(),
                                                   door.Handle())) == ErrorCode::TypeMismatch);

            PropertyPathBuffer locked;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("locked"), locked));
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, locked.View(), door.Handle()));
            CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, locked.View(),
                                                   other.Handle())) == ErrorCode::TypeMismatch);
            CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, locked.View(),
                                                   doomed.Handle())) == ErrorCode::Destroyed);
            CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, locked.View(),
                                                   stranger.Handle())) == ErrorCode::WrongContext);
            CHECK(ReadWeak(objects, handle, locked.View()) == door.Handle());
            CHECK(ApplyCalls(objects, handle) == 0);
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        REQUIRE(foreign.Shutdown(foreign.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

// 쓰기 검사는 ReadOnly 자리를 받고 weak 아닌 자리·기대 타입 아닌 대상을 같은 오류로 거부하며 값을
// 바꾸지 않는다. 묶음 게시 구간(쓰기를 막는 구간 — encode 고정과 같은 Busy) 안의 복원 쓰기는
// Busy이고 값은 그대로다.
TEST(WeakObjectRefRestore_CheckWritesNothingAndBusyInsideBatch) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(RegisterFixture(types));
    {
        ObjectRegistry objects(allocator, types, {0x575252, 5});
        const auto access = objects.OwnerAccess();
        {
            auto lease = types.Acquire(TypeIdOf<WeakRestoreHolder>());
            REQUIRE(lease);
            RootRef<WeakRestoreHolder> holder = New<WeakRestoreHolder>(objects);
            RootRef<WeakHolder> door = New<WeakHolder>(objects);
            RootRef<WeakOther> other = New<WeakOther>(objects);
            const ObjectHandle handle = holder.Handle();
            PropertyPathBuffer locked;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("locked"), locked));
            PropertyPathBuffer count;
            REQUIRE(ParsePropertyPath(lease.Value(), StringView("count"), count));

            REQUIRE(PathCheckRestoreWeakReference(objects, access, handle, locked.View(),
                                                  door.Handle()));
            CHECK(ReadWeak(objects, handle, locked.View()).IsNull());
            CHECK(ErrorOf(PathCheckRestoreWeakReference(objects, access, handle, count.View(),
                                                        door.Handle())) == ErrorCode::TypeMismatch);
            CHECK(ErrorOf(PathCheckRestoreWeakReference(objects, access, handle, locked.View(),
                                                        other.Handle())) ==
                  ErrorCode::TypeMismatch);

            auto stamp = objects.MutationStamp(access, handle);
            REQUIRE(stamp);
            {
                // 구간은 owner Borrow를 쥔 채 연다(구간을 닫은 뒤 놓는다).
                auto borrowed = objects.Resolve<WeakRestoreHolder>(access, handle);
                REQUIRE(borrowed);
                auto batch = objects.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                CHECK(ErrorOf(PathRestoreWeakReference(objects, access, handle, locked.View(),
                                                       door.Handle())) == ErrorCode::Busy);
                batch.Value().End();
            }

            CHECK(ReadWeak(objects, handle, locked.View()).IsNull());
            REQUIRE(
                PathRestoreWeakReference(objects, access, handle, locked.View(), door.Handle()));
            CHECK(ReadWeak(objects, handle, locked.View()) == door.Handle());
        }

        REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(types.Shutdown());
}

} // namespace weak_object_ref_restore_tests_file
