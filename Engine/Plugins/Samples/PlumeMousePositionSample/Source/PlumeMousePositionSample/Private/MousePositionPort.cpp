#include <PlumeMousePositionSample/MousePositionPort.h>

#include "MousePositionPortRuntime.h"
#include "PlumeMousePositionAllocator.h"

#include <Core/Move.h>

// MousePositionPort다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절
// — UE UNiagaraDataInterfaceMousePosition은 칸이 없어 Equals·CopyToInternal이 기반 그대로다).
namespace rocks {

MousePositionPort::MousePositionPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool MousePositionPort::Equals(const PlumeDataPort& other) const noexcept {
    (void)other;
    return true;
}

Result<void> MousePositionPort::CopyToInternal(const PlumePortCopyTarget& target,
                                               PlumeDataPort& destination) const noexcept {
    (void)target;
    (void)destination;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
MousePositionPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    auto made = UniquePtr<MousePositionPortRuntime>::TryMake(detail::PlumeMousePositionAllocator());
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
