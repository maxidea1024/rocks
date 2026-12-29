#include <Plume/PlumeDataPort.h>

namespace rocks {

PlumeDataPort::PlumeDataPort(Allocator&) noexcept {
}

Result<void> PlumeDataPort::EmitterDependencies(Array<String>& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

Result<void> PlumeDataPort::ReadsEmitterAttributes(PlumePortAttributeReads& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

Result<void>
PlumeDataPort::CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept {
    (void)out;
    return Result<void>::Success();
}

} // namespace rocks
