#include <Plume/PlumePortDeferredCalls.h>

#include <Core/Move.h>
#include <Platform/Fatal.h>

// 미룬 호출 보관함이다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절).
namespace rocks {

PlumePortDeferredCalls::PlumePortDeferredCalls(Allocator& allocator) noexcept
    : calls_(allocator), warned_(allocator) {
}

Result<void>
PlumePortDeferredCalls::Push(Function<void(const PlumePortCallContext&)>&& call) noexcept {
    if (!call) {
        platform::Fatal("Plume deferred call is empty");
    }

    if (auto reserved = calls_.TryEnsureCapacity(calls_.Size() + 1); !reserved) {
        return reserved;
    }

    (void)calls_.TryPushBack(PlumePortDeferredCall{Move(call)}); // 위에서 자리를 잡았다
    return Result<void>::Success();
}

Array<PlumePortDeferredCall> PlumePortDeferredCalls::Take() noexcept {
    // 옮긴 뒤 원본은 같은 allocator의 빈 배열이다(Array 이동 규칙).
    return Move(calls_);
}

bool PlumePortDeferredCalls::WarnOnce(ObjectHandle key) noexcept {
    for (const ObjectHandle& warned : warned_) {
        if (warned == key) {
            return false;
        }
    }

    if (warned_.Size() >= PlumeDeferredWarnOnceLimit) {
        warned_.Clear();
    }

    (void)warned_.TryPushBack(key); // 할당 실패면 표에 넣지 못해도 경고한다
    return true;
}

usize PlumePortDeferredCalls::Discard() noexcept {
    const usize count = calls_.Size();
    calls_.Clear();
    return count;
}

} // namespace rocks
