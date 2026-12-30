#include <PlumeCompiler/PlumeCompiledScript.h>

#include "PlumeCompilerAllocator.h"

namespace rocks {

PlumeCompiledScript::PlumeCompiledScript() noexcept
    : uniforms(detail::PlumeCompilerAllocator()), uniformSources(detail::PlumeCompilerAllocator()),
      parameters(detail::PlumeCompilerAllocator()),
      parameterSources(detail::PlumeCompilerAllocator()),
      attributesRead(detail::PlumeCompilerAllocator()),
      attributesWritten(detail::PlumeCompilerAllocator()),
      attributesMissing(detail::PlumeCompilerAllocator()),
      attributesChainWritten(detail::PlumeCompilerAllocator()),
      compileTags(detail::PlumeCompilerAllocator()),
      compileTagsEditorOnly(detail::PlumeCompilerAllocator()),
      compileTagsErased(detail::PlumeCompilerAllocator()),
      compileTagsEditorOnlyErased(detail::PlumeCompilerAllocator()),
      messages(detail::PlumeCompilerAllocator()), linkSlots(detail::PlumeCompilerAllocator()),
      eventsWritten(detail::PlumeCompilerAllocator()), eventsRead(detail::PlumeCompilerAllocator()),
      staticVariablesWritten(detail::PlumeCompilerAllocator()),
      ports(detail::PlumeCompilerAllocator()), externals(detail::PlumeCompilerAllocator()) {
}

} // namespace rocks
