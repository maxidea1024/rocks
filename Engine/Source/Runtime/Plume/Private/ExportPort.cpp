#include "PlumeAllocator.h"
#include "PlumeExportPortRuntime.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Plume/ExportPort.h>
#include <Plume/PlumePortRuntimeSource.h>

// Export 포트다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.1절).
namespace rocks {

ExportPort::ExportPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool ExportPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& port = static_cast<const ExportPort&>(other);
    return port.callbackHandlerParameter.name == callbackHandlerParameter.name &&
           port.gpuAllocationMode == gpuAllocationMode &&
           port.gpuAllocationFixedSize == gpuAllocationFixedSize &&
           port.gpuAllocationPerParticleSize == gpuAllocationPerParticleSize;
}

Result<void> ExportPort::CopyToInternal(const PlumePortCopyTarget& target,
                                        PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& port = static_cast<ExportPort&>(destination);
    port.callbackHandlerParameter.name = callbackHandlerParameter.name;
    port.gpuAllocationMode = gpuAllocationMode;
    port.gpuAllocationFixedSize = gpuAllocationFixedSize;
    port.gpuAllocationPerParticleSize = gpuAllocationPerParticleSize;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
ExportPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    // UE ClampMin 0이다(조용히 고치지 않는다 — 9.15.1절).
    if (!math::IsFinite(gpuAllocationPerParticleSize) || gpuAllocationPerParticleSize < 0.0f) {
        return RuntimeResult::Failure(ErrorCode::InvalidArgument);
    }

    String name(detail::PlumeAllocator());
    const Name handler = callbackHandlerParameter.name;
    if (!handler.IsNone()) {
        NamePool* names = source.registry != nullptr ? source.registry->Names() : nullptr;
        if (names == nullptr) {
            return RuntimeResult::Failure(ErrorCode::InvalidArgument);
        }

        auto lease = names->Acquire(handler);
        if (!lease) {
            return RuntimeResult::Failure(lease.Error());
        }

        if (auto assigned = name.TryAssign(lease.Value().View()); !assigned) {
            return RuntimeResult::Failure(assigned.Error());
        }
    }

    auto made = UniquePtr<PlumeExportPortRuntime>::TryMake(detail::PlumeAllocator(), Move(name));
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
