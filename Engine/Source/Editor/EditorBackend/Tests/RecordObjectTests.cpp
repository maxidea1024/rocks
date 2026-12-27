#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectCapture.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PackageTrackerTestSupport.h"

// 객체 통째 기록 시험이다(TransactionHistory::RecordObject — Docs/Design/MeshEditor 10.9절 2):
// 편집 진입점을 거치지 않고 고친 객체의 왕복, 앞선 기록이 있는 단계의 첫 기록 규칙, 기록할 수 없는
// 필드가 있을 때와 할당 실패마다 아무것도 바뀌지 않음, 거부, Cancel. 실제 에셋 형의 왕복은
// EditorMesh의 MeshRecordObjectTests.cpp가 본다.
namespace record_object_tests_file {

using namespace rocks;
using namespace rocks::editor;
using package_tracker_test::TestPackageId;
using package_tracker_test::TestPackageTracker;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignNest;
using reflection_fixture::AssignNestHolder;
using reflection_fixture::AssignTarget;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

constexpr uint64 PackageLow = 1;

// 할당 실패 시험이 도는 횟수의 상한이다(이 안에 모든 할당 지점을 지난다).
constexpr uint64 MaxAttempts = 400;

// 모든 필드를 기록할 수 있는 AssignNestHolder와 그럴 수 없는 AssignHolder(정적 배열 참조·Registry
// 컨테이너를 담은 struct)를 한 패키지에 둔다.
struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x5245434f, 1}), access(registry.OwnerAccess()),
          editing(allocator_, registry, registry.OwnerAccess()) {
    }

    ~Fixture() {
        editing.History().SetPackageTracker(nullptr);
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto nest =
            registry.NewObject<AssignNestHolder>(access, TypeIdOf<AssignNestHolder>(), {}, {});
        auto mixed = registry.NewObject<AssignHolder>(access, TypeIdOf<AssignHolder>(), {}, {});
        auto linked = registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
        if (!nest || !mixed || !linked) {
            return false;
        }

        nestRoot = Move(nest.Value());
        mixedRoot = Move(mixed.Value());
        targetRoot = Move(linked.Value());
        holder = nestRoot.Handle();
        refused = mixedRoot.Handle();
        target = targetRoot.Handle();
        auto lease = types.Acquire(TypeIdOf<AssignHolder>());
        const AssetId package = TestPackageId(PackageLow);
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("count"), countPath) ||
            !tracker.Open(package) || !tracker.Assign(holder, package) ||
            !tracker.Assign(refused, package) || !editing.Start()) {
            return false;
        }

        History().SetPackageTracker(&tracker);
        return true;
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    // 원소 하나를 더하고 n과 mixed를 채운다(편집 진입점 밖 — 임포터처럼 바로 쓴다).
    bool AddNest(int32 n) noexcept {
        auto borrowed = registry.Resolve<AssignNestHolder>(access, holder);
        auto object = borrowed ? borrowed.Value().Get()
                               : Result<AssignNestHolder*>::Failure(borrowed.Error());
        if (!object) {
            return false;
        }

        auto index = registry.AddElement(access, holder, object.Value()->nests);
        if (!index) {
            return false;
        }

        AssignNest& nest = object.Value()->nests[index.Value()];
        nest.n = n;
        nest.mixed.weight = n;
        return registry
            .SetElementReference(access, holder, object.Value()->nests, index.Value(),
                                 nest.mixed.link, target)
            .IsOk();
    }

    usize NestCount() noexcept {
        auto borrowed = registry.Resolve<AssignNestHolder>(access, holder);
        auto object = borrowed ? borrowed.Value().Get()
                               : Result<AssignNestHolder*>::Failure(borrowed.Error());
        return object ? object.Value()->nests.Size() : MaxSize;
    }

    bool Dirty() const noexcept {
        return tracker.Dirty(TestPackageId(PackageLow));
    }

    Result<EditOutcome> SetCount(int64 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {refused};
        return EditField(registry, access, objects, countPath.View(), field,
                         EditChangeKind::Committed, EditOrigin::User);
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    TestPackageTracker tracker;
    RootRef<AssignNestHolder> nestRoot;
    RootRef<AssignHolder> mixedRoot;
    RootRef<AssignTarget> targetRoot;
    ObjectHandle holder{};
    ObjectHandle refused{};
    ObjectHandle target{};
    PropertyPathBuffer countPath;
    // 기록부는 Registry·객체 root보다 먼저 부서진다(선언 순서).
    RegistryEditing editing;
};

// 쓰기 콜백 안에서 RecordObject를 부른다(열린 편집 — Busy).
struct RecordProbe {
    Fixture& fixture;
    ErrorCode seen = ErrorCode::None;
};

EditWrite ProbeRecord(void* user, ObjectHandle, uint32) noexcept {
    auto& probe = *static_cast<RecordProbe*>(user);
    probe.seen = ErrorOf(probe.fixture.History().RecordObject(probe.fixture.holder));
    return EditWrite{EditWriteState::NotWritten, false, ErrorCode::None};
}

} // namespace

// 기록한 뒤 객체를 바로 고치면 undo·redo가 고치기 전후로 오간다. 패키지는 기록과 함께 dirty이고
// undo가 깨끗하게 되돌린다. 같은 객체를 다시 기록해도 첫 기록이 남는다.
TEST(RecordObject_RoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.AddNest(1));
    CHECK(!fixture.Dirty());
    {
        TransactionScope scope(history, "Reimport");
        REQUIRE(history.RecordObject(fixture.holder));
        CHECK(fixture.Dirty());
        REQUIRE(fixture.AddNest(2));
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(3));
    }

    REQUIRE(history.UndoCount() == 1);
    CHECK(fixture.NestCount() == 3);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && !undone.Value().incomplete);
    CHECK(fixture.NestCount() == 1);
    CHECK(!fixture.Dirty());
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(history.Redo());
    CHECK(fixture.NestCount() == 3);
    CHECK(fixture.Dirty());
    REQUIRE(fixture.registry.Collect(fixture.access));
}

// 기록할 수 없는 필드가 있으면 Unsupported이고 Transaction과 dirty는 그대로다: 앞선 편집의 기록만
// 남는다.
TEST(RecordObject_RefusedFieldChangesNothing) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Refused");
        CHECK(ErrorOf(history.RecordObject(fixture.refused)) == ErrorCode::Unsupported);
        CHECK(!fixture.Dirty());
        CHECK(history.BoxCount() == 0);
    }

    CHECK(history.UndoCount() == 0);
    {
        TransactionScope scope(history, "Edited");
        REQUIRE(fixture.SetCount(4));
        CHECK(ErrorOf(history.RecordObject(fixture.refused)) == ErrorCode::Unsupported);
        CHECK(history.BoxCount() == 1);
    }

    REQUIRE(history.UndoCount() == 1);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 1 && !undone.Value().incomplete);
}

// Transaction 밖 NotFound, 편집 쓰기 안 Busy, 죽은 객체 거부. Cancel은 고치기 전 값과 dirty로
// 되돌린다.
TEST(RecordObject_EntryChecksAndCancel) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    CHECK(ErrorOf(history.RecordObject(fixture.holder)) == ErrorCode::NotFound);
    CHECK(!fixture.Dirty());

    auto opened = history.Begin("Checks");
    REQUIRE(opened);
    CHECK(ErrorOf(history.RecordObject(ObjectHandle{})) != ErrorCode::None);
    RecordProbe probe{fixture};
    const ObjectHandle objects[] = {fixture.refused};
    const EditItem items[] = {{fixture.countPath.View()}};
    EditRequest request;
    request.objects = objects;
    request.items = items;
    request.origin = EditOrigin::User;
    REQUIRE(EditObjects(fixture.registry, fixture.access, request, &ProbeRecord, &probe));
    CHECK(probe.seen == ErrorCode::Busy);

    REQUIRE(history.RecordObject(fixture.holder));
    REQUIRE(fixture.AddNest(1));
    CHECK(fixture.Dirty());
    auto canceled = history.Cancel(opened.Value());
    REQUIRE(canceled);
    CHECK(canceled.Value().objects.failed == 0);
    CHECK(fixture.NestCount() == 0);
    CHECK(!fixture.Dirty());
    CHECK(history.UndoCount() == 0);
}

// 뜬 뒤 여러 번 고쳐도 한 번에 되쓰고, 되쓰기가 실행 취소 단계 하나다. 깨끗할 때 떴으면 되쓴 뒤
// 깨끗하다. undo하면 고친 내용과 dirty가 돌아오고 그 앞의 단계도 이어서 되돌린다.
TEST(ObjectCapture_RestoreIsOneUndoStep) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.AddNest(1));
    ObjectCapture capture;
    CHECK(capture.IsEmpty() && capture.Object().IsNull());
    REQUIRE(history.CaptureObject(fixture.holder, capture));
    CHECK(capture.Object() == fixture.holder);
    CHECK(history.UndoCount() == 0 && !fixture.Dirty());
    for (int32 edit = 0; edit < 2; ++edit) {
        TransactionScope scope(history, "Edit");
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(edit + 2));
    }

    CHECK(fixture.NestCount() == 3 && fixture.Dirty());
    // 떠 둔 참조 대상은 기록과 객체가 놓아도 남는다.
    REQUIRE(fixture.registry.Collect(fixture.access));
    auto restored = history.RestoreObject(capture, "Discard");
    REQUIRE(restored);
    CHECK(capture.IsEmpty());
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty());
    REQUIRE(history.UndoCount() == 3);
    CHECK(history.NextUndoTitle() == StringView("Discard"));
    CHECK(history.RedoCount() == 0);
    REQUIRE(fixture.registry.Collect(fixture.access));

    REQUIRE(history.Undo());
    CHECK(fixture.NestCount() == 3 && fixture.Dirty());
    REQUIRE(history.Undo());
    CHECK(fixture.NestCount() == 2);
    REQUIRE(history.Redo());
    REQUIRE(history.Redo());
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty());
}

// 고친 채로 뜨면 되쓴 뒤에도 dirty다. 뜬 뒤 저장했으면 되쓴 내용이 디스크와 다르므로 dirty다.
TEST(ObjectCapture_PackageState) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectCapture clean;
    REQUIRE(history.CaptureObject(fixture.holder, clean));
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(1));
    }

    ObjectCapture edited;
    REQUIRE(history.CaptureObject(fixture.holder, edited));
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(2));
    }

    REQUIRE(history.RestoreObject(edited, "Discard"));
    CHECK(fixture.NestCount() == 1 && fixture.Dirty());
    fixture.tracker.Save(TestPackageId(PackageLow));
    CHECK(!fixture.Dirty());
    REQUIRE(history.RestoreObject(clean, "Discard"));
    CHECK(fixture.NestCount() == 0 && fixture.Dirty());
    REQUIRE(history.Undo());
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty());
}

// 빈 사본·열린 Transaction·기록할 수 없는 필드·죽은 객체는 거부하고 아무것도 바꾸지 않는다. 거부한
// 되쓰기는 redo 목록도 지우지 않는다.
TEST(ObjectCapture_Refusals) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    ObjectCapture capture;
    CHECK(ErrorOf(history.RestoreObject(capture, "Discard")) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(history.CaptureObject(ObjectHandle{}, capture)) != ErrorCode::None);
    CHECK(ErrorOf(history.CaptureObject(fixture.refused, capture)) == ErrorCode::Unsupported);
    CHECK(capture.IsEmpty());

    REQUIRE(history.CaptureObject(fixture.holder, capture));
    {
        TransactionScope scope(history, "Open");
        CHECK(ErrorOf(history.RestoreObject(capture, "Discard")) == ErrorCode::Busy);
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(1));
    }

    CHECK(!capture.IsEmpty());
    REQUIRE(history.Undo());
    CHECK(history.RedoCount() == 1);
    // 다른 기록이 남아 있도록 다른 객체의 편집을 되돌린 채 뜬 객체를 끝낸다.
    fixture.nestRoot = RootRef<AssignNestHolder>{};
    REQUIRE(fixture.registry.RequestDestroy(fixture.access, fixture.holder));
    CHECK(ErrorOf(history.RestoreObject(capture, "Discard")) != ErrorCode::None);
    CHECK(!capture.IsEmpty());
    CHECK(history.RedoCount() == 1 && history.UndoCount() == 0);
}

// 뜨기와 되쓰기의 할당 실패마다 객체·기록부·dirty가 그대로이고 사본을 다시 쓸 수 있다.
TEST(ObjectCapture_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Fixture fixture(failing);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.AddNest(1));
    ObjectCapture capture;
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto captured = history.CaptureObject(fixture.holder, capture);
        failing.DisableFailure();
        if (captured) {
            break;
        }

        REQUIRE(captured.Error() == ErrorCode::OutOfMemory);
        REQUIRE(capture.IsEmpty() && history.UndoCount() == 0);
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(2));
    }

    for (attempt = 1; attempt <= MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto restored = history.RestoreObject(capture, "Discard");
        failing.DisableFailure();
        if (restored) {
            break;
        }

        REQUIRE(restored.Error() == ErrorCode::OutOfMemory);
        REQUIRE(!capture.IsEmpty() && history.UndoCount() == 1);
        REQUIRE(fixture.NestCount() == 2 && fixture.Dirty());
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty());
}

// 뜬 내용을 다른 객체에 써도 사본은 남는다. 할당이 실패하면 둘 다 그대로다.
TEST(ObjectCapture_CopiesToAnotherObject) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Fixture fixture(failing);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.AddNest(1));
    ObjectCapture capture;
    auto other = fixture.registry.NewObject<AssignNestHolder>(fixture.access,
                                                              TypeIdOf<AssignNestHolder>(), {}, {});
    REQUIRE(other);
    const ObjectHandle copy = other.Value().Handle();
    CHECK(ErrorOf(history.CopyCapture(capture, copy)) == ErrorCode::InvalidArgument);
    REQUIRE(history.CaptureObject(fixture.holder, capture));
    CHECK(ErrorOf(history.CopyCapture(capture, fixture.holder)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(history.CopyCapture(capture, fixture.refused)) != ErrorCode::None);
    CHECK(!capture.IsEmpty());
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(history.RecordObject(fixture.holder));
        REQUIRE(fixture.AddNest(2));
    }

    const auto countOf = [&fixture](ObjectHandle object) noexcept {
        auto borrowed = fixture.registry.Resolve<AssignNestHolder>(fixture.access, object);
        auto value = borrowed ? borrowed.Value().Get()
                              : Result<AssignNestHolder*>::Failure(borrowed.Error());
        return value ? value.Value()->nests.Size() : MaxSize;
    };
    uint64 attempt = 1;
    for (; attempt <= MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto copied = history.CopyCapture(capture, copy);
        failing.DisableFailure();
        if (copied) {
            break;
        }

        REQUIRE(copied.Error() == ErrorCode::OutOfMemory);
        REQUIRE(!capture.IsEmpty() && countOf(copy) == 0);
    }

    REQUIRE(attempt > 1 && attempt <= MaxAttempts);
    CHECK(countOf(copy) == 1 && fixture.NestCount() == 2);
    CHECK(capture.Object() == fixture.holder && history.UndoCount() == 1);
    // 한 번 더 써도 같고, 사본은 여전히 되쓸 수 있다.
    REQUIRE(history.CopyCapture(capture, copy));
    CHECK(countOf(copy) == 1);
    REQUIRE(history.RestoreObject(capture, "Discard"));
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty() && countOf(copy) == 1);
}

// 할당 실패마다 Transaction·dirty·객체가 그대로이고, 실패가 없어지는 회차의 기록은 온전하다.
// 삼켜진 할당 실패(기록은 성공인데 패키지 기록이 빠짐)도 실패로 본다.
TEST(RecordObject_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Fixture fixture(failing);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.AddNest(1));
    {
        TransactionScope scope(history, "Record");
        uint64 attempt = 1;
        for (; attempt <= MaxAttempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto recorded = history.RecordObject(fixture.holder);
            const bool failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            REQUIRE(static_cast<bool>(recorded) == !failed);
            if (recorded) {
                break;
            }

            REQUIRE(recorded.Error() == ErrorCode::OutOfMemory);
            REQUIRE(history.BoxCount() == 0 && !fixture.Dirty() && fixture.NestCount() == 1);
        }

        REQUIRE(attempt > 1 && attempt <= MaxAttempts);
        CHECK(fixture.Dirty());
        REQUIRE(fixture.AddNest(2));
    }

    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && !undone.Value().incomplete);
    CHECK(fixture.NestCount() == 1 && !fixture.Dirty());
}

} // namespace record_object_tests_file
