#include <PlumeCompiler/PlumeIrScript.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeIrScript::PlumeIrScript() noexcept
    : dataSets_(detail::PlumeCompilerAllocator()), uniforms_(detail::PlumeCompilerAllocator()),
      externals_(detail::PlumeCompilerAllocator()),
      externalTypes_(detail::PlumeCompilerAllocator()), scopes_(detail::PlumeCompilerAllocator()),
      names_(detail::PlumeCompilerAllocator()), instructions_(detail::PlumeCompilerAllocator()),
      operands_(detail::PlumeCompilerAllocator()) {
}

PlumeIrExternal PlumeIrScript::External(uint32 index) const noexcept {
    const ExternalEntry& entry = externals_[index];
    PlumeIrExternal external;
    external.portSlot = entry.portSlot;
    external.flags = entry.flags;
    external.name = StringView(names_.Data() + entry.nameOffset, entry.nameBytes);
    external.inputs = externalTypes_.View().Slice(entry.firstType, entry.inputCount);
    external.outputs =
        externalTypes_.View().Slice(entry.firstType + entry.inputCount, entry.outputCount);
    return external;
}

StringView PlumeIrScript::StatScope(uint32 index) const noexcept {
    const ScopeEntry& entry = scopes_[index];
    return StringView(names_.Data() + entry.nameOffset, entry.nameBytes);
}

} // namespace rocks
