#include "PlumeAllocator.h"
#include "PlumeEmitterPropertiesPortRuntime.h"

#include <Core/Move.h>
#include <Plume/EmitterPropertiesPort.h>
#include <Plume/PlumeEmitterBindingResolve.h>

// 이미터 속성 포트다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절).
namespace rocks {

EmitterPropertiesPort::EmitterPropertiesPort(Allocator& allocator) noexcept
    : PlumeDataPort(allocator), emitterBinding(allocator) {
}

bool EmitterPropertiesPort::Equals(const PlumeDataPort& other) const noexcept {
    return PlumeSameEmitterBinding(static_cast<const EmitterPropertiesPort&>(other).emitterBinding,
                                   emitterBinding);
}

Result<void> EmitterPropertiesPort::CopyToInternal(const PlumePortCopyTarget& target,
                                                   PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<EmitterPropertiesPort&>(destination);
    if (auto assigned =
            port.emitterBinding.emitterName.TryAssign(emitterBinding.emitterName.View());
        !assigned) {
        return assigned;
    }

    port.emitterBinding.mode = emitterBinding.mode;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
EmitterPropertiesPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    String name(detail::PlumeAllocator());
    if (auto assigned = name.TryAssign(emitterBinding.emitterName.View()); !assigned) {
        return RuntimeResult::Failure(assigned.Error());
    }

    auto made = UniquePtr<PlumeEmitterPropertiesPortRuntime>::TryMake(
        detail::PlumeAllocator(), emitterBinding.mode, Move(name));
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
