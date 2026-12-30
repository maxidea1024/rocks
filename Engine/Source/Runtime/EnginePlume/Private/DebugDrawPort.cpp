#include <EnginePlume/DebugDrawPort.h>

#include "DebugDrawPortRuntime.h"
#include "EnginePlumeAllocator.h"

#include <Core/Move.h>

// DebugDrawPort다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.1절 — UE
// UNiagaraDataInterfaceDebugDraw Equals·CopyToInternal).
namespace rocks {

DebugDrawPort::DebugDrawPort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
}

bool DebugDrawPort::Equals(const PlumeDataPort& other) const noexcept {
    const auto& debugDraw = static_cast<const DebugDrawPort&>(other);
    return debugDraw.overrideMaxLineInstances == overrideMaxLineInstances;
}

Result<void> DebugDrawPort::CopyToInternal(const PlumePortCopyTarget& target,
                                           PlumeDataPort& destination) const noexcept {
    (void)target;
    auto& debugDraw = static_cast<DebugDrawPort&>(destination);
    debugDraw.overrideMaxLineInstances = overrideMaxLineInstances;
    return Result<void>::Success();
}

Result<UniquePtr<PlumePortRuntime>>
DebugDrawPort::MakeRuntime(const PlumePortRuntimeSource& source) const noexcept {
    (void)source;
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    Allocator& allocator = detail::EnginePlumeAllocator();
    auto made =
        UniquePtr<DebugDrawPortRuntime>::TryMake(allocator, allocator, overrideMaxLineInstances);
    if (!made) {
        return RuntimeResult::Failure(made.Error());
    }

    return RuntimeResult::Success(Move(made.Value()));
}

} // namespace rocks
