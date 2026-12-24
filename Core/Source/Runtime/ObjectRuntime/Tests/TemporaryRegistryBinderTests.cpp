#include <Core/Memory/SystemAllocator.h>
#include <Object/ObjectRegistry.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 임시 Registry binder 자리의 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절):
// TypeRegistry 하나에 binder 하나만 걸리고, 떼면 다시 걸 수 있으며, 걸기는 소유 스레드만 한다.
// 묶어야 만들 수 있는 타입은 값이 객체 밖에 있는 타입과 등록되지 않은 타입이다.
using namespace rocks;
namespace temporary_registry_binder_tests_file {

namespace {

constexpr TypeId PlainSlotType{0x54524253ull, 1};
constexpr TypeId HostedSlotType{0x54524253ull, 2};
constexpr TypeId UnknownSlotType{0x54524253ull, 3};
constexpr uint32 ForeignSlotWaitMs = 10000;

struct SlotObject final : Object {};

class IdleBinder final : public TemporaryRegistryBinder {
public:
    Result<void> Bind(ObjectRegistry&) const noexcept override {
        return Result<void>::Success();
    }

    void Release(ObjectRegistry&) const noexcept override {
    }
};

Result<void> AttachSlotObject(const RuntimeExternalInstanceOps&, ObjectHandle, Object&) noexcept {
    return Result<void>::Success();
}

void ReleaseSlotObject(const RuntimeExternalInstanceOps&, ObjectHandle) noexcept {
}

// 다른 스레드에서 걸어 본 결과와 본 binder다.
struct ForeignSlot {
    TypeRegistry* types = nullptr;
    const TemporaryRegistryBinder* binder = nullptr;
    const TemporaryRegistryBinder* seen = nullptr;
    ErrorCode error = ErrorCode::None;
};

void SetFromForeignThread(void* context) noexcept {
    auto& state = *static_cast<ForeignSlot*>(context);
    auto set = state.types->SetTemporaryRegistryBinder(state.binder);
    state.error = set ? ErrorCode::None : set.Error();
    state.seen = state.types->GetTemporaryRegistryBinder();
}

} // namespace

TEST(TemporaryRegistryBinder_OnePerTypeRegistry) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    TypeRegistry others(allocator);
    IdleBinder first;
    IdleBinder second;
    CHECK(types.GetTemporaryRegistryBinder() == nullptr);
    REQUIRE(types.SetTemporaryRegistryBinder(&first));
    CHECK(types.GetTemporaryRegistryBinder() == &first);
    // 다른 등록소와는 관계없다.
    CHECK(others.GetTemporaryRegistryBinder() == nullptr);
    REQUIRE(others.SetTemporaryRegistryBinder(&second));

    // 둘째는 거절하고 첫째가 남는다.
    CHECK(types.SetTemporaryRegistryBinder(&second).Error() == ErrorCode::AlreadyExists);
    CHECK(types.GetTemporaryRegistryBinder() == &first);

    // 떼면 다른 것을 걸 수 있다. 빈 자리를 떼도 성공이다.
    REQUIRE(types.SetTemporaryRegistryBinder(nullptr));
    CHECK(types.GetTemporaryRegistryBinder() == nullptr);
    REQUIRE(types.SetTemporaryRegistryBinder(nullptr));
    REQUIRE(types.SetTemporaryRegistryBinder(&second));
    CHECK(types.GetTemporaryRegistryBinder() == &second);
}

TEST(TemporaryRegistryBinder_OwnerThreadSets) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    IdleBinder binder;
    IdleBinder foreign;
    REQUIRE(types.SetTemporaryRegistryBinder(&binder));
    ForeignSlot state{&types, &foreign};
    platform::Thread thread;
    REQUIRE(thread.Start(SetFromForeignThread, &state) == platform::ThreadStatus::Success);
    REQUIRE(thread.WaitForCompletion(ForeignSlotWaitMs) == platform::WaitResult::Signaled);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(state.error == ErrorCode::WrongThread);
    // 읽기는 어느 스레드에서나 된다.
    CHECK(state.seen == &binder);
    CHECK(types.GetTemporaryRegistryBinder() == &binder);
}

TEST(TemporaryRegistryBinder_NeededByHostedAndUnknownTypes) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    REQUIRE(types.Register(TypeSchema{PlainSlotType, 1, {}, {"SlotPlain", 9}},
                           MakeRuntimeTypeOps<SlotObject>()));
    auto hosted = MakeRuntimeTypeOps<SlotObject>();
    hosted.externalInstance.context = &types;
    hosted.externalInstance.attach = &AttachSlotObject;
    hosted.externalInstance.release = &ReleaseSlotObject;
    REQUIRE(types.Register(TypeSchema{HostedSlotType, 1, {}, {"SlotHosted", 10}}, hosted));
    CHECK(!NeedsTemporaryRegistryBinder(types, PlainSlotType));
    CHECK(NeedsTemporaryRegistryBinder(types, HostedSlotType));
    CHECK(NeedsTemporaryRegistryBinder(types, UnknownSlotType));
}

} // namespace temporary_registry_binder_tests_file
