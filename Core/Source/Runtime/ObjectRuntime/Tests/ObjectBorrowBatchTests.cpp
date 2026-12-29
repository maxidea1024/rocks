#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 객체 여럿을 한 잠금에 빌리는 ObjectRegistry::ResolveMany와, 주소까지 함께 얻는 Resolve를 본다.
using namespace rocks;
namespace object_borrow_batch_tests_file {

namespace {

constexpr Guid FirstType{0x42415443484f4e45ULL, 1};
constexpr Guid SecondType{0x42415443484f4e45ULL, 2};

struct First final : Object {
    uint32 value = 0;

    void Trace(TraceVisitor&) const noexcept {
    }
};

struct Second final : Object {
    void Trace(TraceVisitor&) const noexcept {
    }
};

struct Bed {
    explicit Bed(uint64 world) noexcept
        : types(allocator), registry((Register(), allocator), types, {701, world}) {
    }

    ~Bed() noexcept {
        CHECK(registry.Shutdown(registry.OwnerAccess()));
        CHECK(types.Shutdown());
    }

    void Register() noexcept {
        CHECK(types.Register({FirstType, 1, {}, {}}, MakeRuntimeTypeOps<First>()));
        CHECK(types.Register({SecondType, 1, {}, {}}, MakeRuntimeTypeOps<Second>()));
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ObjectRegistry registry;
};

} // namespace

TEST(ObjectBorrowBatch_LendsTheAddressesOfLivingObjects) {
    Bed bed(1);
    const auto access = bed.registry.OwnerAccess();
    auto one = bed.registry.NewObject<First>(access, FirstType);
    auto two = bed.registry.NewObject<First>(access, FirstType);
    auto other = bed.registry.NewObject<Second>(access, SecondType);
    auto doomed = bed.registry.NewObject<First>(access, FirstType);
    REQUIRE(one && two && other && doomed);
    REQUIRE(bed.registry.RequestDestroy(access, doomed.Value().Handle()));

    // 같은 것이 두 번, 타입이 다른 것, null, 파괴를 부탁한 것, 자리의 범위 밖, 다른 registry의 것.
    ObjectHandle beyond = one.Value().Handle();
    beyond.slot = NumericLimits<uint32>::Max();
    ObjectHandle foreign = one.Value().Handle();
    ++foreign.registry;
    ObjectHandle old = one.Value().Handle();
    ++old.generation;
    const ObjectHandle handles[] = {one.Value().Handle(),
                                    two.Value().Handle(),
                                    other.Value().Handle(),
                                    ObjectHandle{},
                                    doomed.Value().Handle(),
                                    one.Value().Handle(),
                                    beyond,
                                    foreign,
                                    old};
    BorrowBatch<First> batch;
    CHECK(batch.Size() == 0);
    REQUIRE(bed.registry.ResolveMany(access, Span<const ObjectHandle>(handles), batch));
    CHECK(batch.Size() == 9);

    auto single = bed.registry.Resolve<First>(access, one.Value().Handle());
    REQUIRE(single);
    CHECK(batch.At(0) == single.Value().Get().Value());
    CHECK(batch.At(1) != nullptr && batch.At(1) != batch.At(0));
    CHECK(batch.At(5) == batch.At(0));
    for (const uint32 index : {2u, 3u, 4u, 6u, 7u, 8u}) {
        CHECK(batch.At(index) == nullptr);
    }

    // 타입을 가리지 않으면 다른 타입도 준다.
    BorrowBatch<> any;
    REQUIRE(bed.registry.ResolveMany(access, Span<const ObjectHandle>(handles), any));
    CHECK(any.At(2) != nullptr && any.At(4) == nullptr);
    single.Value().Reset();
    any.Reset();
    CHECK(any.Size() == 0);

    // 빌린 동안 GC가 돌지 않고, 모두 돌려주면 돈다. 같은 것을 두 번 빌렸으므로 두 번 돌려준다.
    CHECK(bed.registry.Collect(access).Error() == ErrorCode::Busy);
    batch.Reset();
    batch.Reset();
    CHECK(bed.registry.Collect(access));
}

TEST(ObjectBorrowBatch_ReturnsTheEarlierLoanFirst) {
    Bed bed(2);
    const auto access = bed.registry.OwnerAccess();
    auto one = bed.registry.NewObject<First>(access, FirstType);
    REQUIRE(one);
    ObjectHandle handles[BorrowBatch<First>::MaxCount + 1];
    for (ObjectHandle& handle : handles) {
        handle = one.Value().Handle();
    }

    const Span<const ObjectHandle> all(handles);
    {
        BorrowBatch<First> batch;
        REQUIRE(bed.registry.ResolveMany(access, all.Left(BorrowBatch<First>::MaxCount), batch));
        CHECK(batch.Size() == BorrowBatch<First>::MaxCount);
        CHECK(batch.At(BorrowBatch<First>::MaxCount - 1) != nullptr);
        REQUIRE(bed.registry.ResolveMany(access, all.Left(1), batch));
        CHECK(batch.Size() == 1);

        // 너무 많으면 하나도 빌리지 않는다. 앞서 빌린 것은 돌려줬다.
        CHECK(bed.registry.ResolveMany(access, all, batch).Error() == ErrorCode::InvalidArgument);
        CHECK(batch.Size() == 0);
        CHECK(bed.registry.Collect(access));

        REQUIRE(bed.registry.ResolveMany(access, Span<const ObjectHandle>(), batch));
        CHECK(batch.Size() == 0);
        CHECK(bed.registry.Collect(access));
        REQUIRE(bed.registry.ResolveMany(access, all.Left(2), batch));
    }

    CHECK(bed.registry.Collect(access)); // 소멸자가 돌려줬다
}

namespace {

struct ForeignLoan {
    ObjectRegistry* registry;
    ObjectAccessContext access;
    ObjectHandle handle;
    ErrorCode many = ErrorCode::None;
    ErrorCode one = ErrorCode::None;
};

void BorrowOnForeignThread(void* raw) noexcept {
    auto& loan = *static_cast<ForeignLoan*>(raw);
    BorrowBatch<First> batch;
    First* object = nullptr;
    loan.many =
        loan.registry->ResolveMany(loan.access, Span<const ObjectHandle>(&loan.handle, 1), batch)
            .Error();
    loan.one = loan.registry->Resolve(loan.access, loan.handle, object).Error();
}

} // namespace

TEST(ObjectBorrowBatch_ChecksWhatASingleLoanChecks) {
    Bed bed(3);
    const auto access = bed.registry.OwnerAccess();
    const ObjectAccessContext wrong{{701, 99}};
    auto one = bed.registry.NewObject<First>(access, FirstType);
    REQUIRE(one);
    const ObjectHandle handle = one.Value().Handle();
    const Span<const ObjectHandle> handles(&handle, 1);
    BorrowBatch<First> batch;
    First* object = nullptr;

    CHECK(bed.registry.ResolveMany(wrong, handles, batch).Error() == ErrorCode::WrongContext);
    CHECK(bed.registry.Resolve(wrong, handle, object).Error() == ErrorCode::WrongContext);
    {
        // 다른 World의 문맥 안에서는 주소를 주지 않는다.
        const ObjectAccessScope scope(wrong);
        CHECK(bed.registry.ResolveMany(access, handles, batch).Error() == ErrorCode::WrongContext);
        CHECK(bed.registry.Resolve(access, handle, object).Error() == ErrorCode::WrongContext);
        CHECK(bed.registry.Resolve<First>(access, handle)); // 주소가 없는 것은 지금처럼 된다
    }

    ForeignLoan loan{.registry = &bed.registry, .access = access, .handle = handle};
    platform::Thread worker;
    if (worker.Start(BorrowOnForeignThread, &loan) != platform::ThreadStatus::Success ||
        worker.WaitForCompletion(10000) != platform::WaitResult::Signaled ||
        worker.Join() != platform::ThreadStatus::Success) {
        platform::Fatal("The borrowing worker did not finish");
    }

    CHECK(loan.many == ErrorCode::WrongThread);
    CHECK(loan.one == ErrorCode::WrongThread);
    CHECK(batch.Size() == 0 && object == nullptr);

    {
        const ObjectAccessScope scope(access);
        auto borrowed = bed.registry.Resolve(access, handle, object);
        REQUIRE(borrowed);
        CHECK(object != nullptr && object == borrowed.Value().Get().Value());
        Second* mistaken = nullptr;
        CHECK(bed.registry.Resolve(access, handle, mistaken).Error() == ErrorCode::TypeMismatch);
        CHECK(mistaken == nullptr);
        CHECK(bed.registry.Collect(access).Error() == ErrorCode::Busy);
    }

    CHECK(bed.registry.Collect(access)); // 실패한 것은 빌린 수를 남기지 않는다
    REQUIRE(bed.registry.RequestDestroy(access, handle));
    CHECK(bed.registry.Resolve(access, handle, object).Error() == ErrorCode::Destroyed);
    one.Value().Reset();
    CHECK(bed.registry.Collect(access));
    CHECK(bed.registry.Resolve(access, handle, object).Error() == ErrorCode::StaleHandle);

    REQUIRE(bed.registry.Shutdown(access));
    CHECK(bed.registry.ResolveMany(access, handles, batch).Error() == ErrorCode::ShuttingDown);
}

TEST(ObjectBorrowBatch_KeepsARetiredObjectUntilItIsReturned) {
    Bed bed(4);
    const auto access = bed.registry.OwnerAccess();
    auto one = bed.registry.NewObject<First>(access, FirstType);
    REQUIRE(one);
    const ObjectHandle handle = one.Value().Handle();
    BorrowBatch<First> batch;
    REQUIRE(bed.registry.ResolveMany(access, Span<const ObjectHandle>(&handle, 1), batch));
    batch.At(0)->value = 7;
    REQUIRE(bed.registry.RequestDestroy(access, handle));
    one.Value().Reset();
    CHECK(bed.registry.Collect(access).Error() == ErrorCode::Busy);
    CHECK(batch.At(0)->IsDestroyRequested());
    batch.Reset();
    CHECK(bed.registry.Collect(access));
    CHECK(bed.registry.InspectLifecycle(access, handle).Error() == ErrorCode::StaleHandle);
}

} // namespace object_borrow_batch_tests_file
