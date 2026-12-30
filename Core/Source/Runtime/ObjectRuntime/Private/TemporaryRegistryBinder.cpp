#include <Object/TemporaryRegistryBinder.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>

// 임시 Registry binder 자리다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절).
namespace rocks {

bool NeedsTemporaryRegistryBinder(TypeRegistry& types, TypeId type) noexcept {
    // 조회 실패(미등록·계수 넘침)는 묶는 쪽으로 답한다. 진짜 오류는 본문 풀기가 알린다.
    const auto lease = types.Acquire(type);
    return !lease || lease.Value().Ops().externalInstance.attach != nullptr;
}

Result<void>
TypeRegistry::SetTemporaryRegistryBinder(const TemporaryRegistryBinder* binder) noexcept {
    if (platform::CurrentThreadId() != ownerThread_) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    platform::LockGuard lock(gate_);
    if (binder != nullptr && temporaryBinder_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    temporaryBinder_ = binder;
    return Result<void>::Success();
}

const TemporaryRegistryBinder* TypeRegistry::GetTemporaryRegistryBinder() const noexcept {
    platform::LockGuard lock(gate_);
    return temporaryBinder_;
}

} // namespace rocks
