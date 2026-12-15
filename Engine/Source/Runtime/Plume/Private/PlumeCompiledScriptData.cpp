#include <Plume/PlumeCompiledScriptData.h>

#include "PlumeAllocator.h"

namespace rocks {

PlumeCompiledScriptData::PlumeCompiledScriptData() noexcept
    : bytecode(detail::PlumeAllocator()), uniforms(detail::PlumeAllocator()) {
}

} // namespace rocks
