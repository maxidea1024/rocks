#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/RegistryEditing.h>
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
