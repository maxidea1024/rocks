#include <PlumeCompiler/PlumeCompiledVmScript.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledVmScript::PlumeCompiledVmScript() noexcept
    : bytecode(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
