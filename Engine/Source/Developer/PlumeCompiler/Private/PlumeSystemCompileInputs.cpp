#include <Base/Compiler.h>
#include <PlumeCompiler/PlumeSystemCompileInputs.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeCompilerAllocator.h"

#include <Platform/Fatal.h>
#include <Plume/PlumeEmitter.generated.h>
#include <Plume/PlumeEmitterVersion.generated.h>
#include <Plume/PlumeScript.generated.h>
#include <Plume/PlumeSystem.generated.h>

namespace rocks {

PlumeSystemCompileInputs::PlumeSystemCompileInputs(
    const nodegraph::NodeTypeRegistry& registryIn) noexcept
    : registry(&registryIn), emitters(detail::PlumeCompilerAllocator()),
      emitterNames(detail::PlumeCompilerAllocator()),
      eventHandlers(detail::PlumeCompilerAllocator()), simStages(detail::PlumeCompilerAllocator()),
      rendererAttributes(detail::PlumeCompilerAllocator()),
      rendererPreviousAttributes(detail::PlumeCompilerAllocator()),
      userParameters(detail::PlumeCompilerAllocator()),
      staticValues(detail::PlumeCompilerAllocator()),
      rapidIterationValues(detail::PlumeCompilerAllocator()),
      constantNames(detail::PlumeCompilerAllocator()),
      constantValues(detail::PlumeCompilerAllocator()),
      emitterObjects(detail::PlumeCompilerAllocator()),
      versionObjects(detail::PlumeCompilerAllocator()),
      scriptObjects(detail::PlumeCompilerAllocator()),
      upgradedGraphs(detail::PlumeCompilerAllocator()) {
}

PlumeSystemCompileRequest PlumeSystemCompileInputs::Request() const noexcept {
    if (systemGraph == nullptr || registry == nullptr) {
        platform::Fatal("PlumeSystemCompileInputs::Request called before the request was built");
    }

    PlumeSystemCompileRequest request{*systemGraph, *registry};
    request.scripts = scripts;
    request.collections = collections;
    request.spawnOutput = spawnOutput;
    request.updateOutput = updateOutput;
    request.emitters = emitters.View();
    request.userParameters = userParameters.View();
    request.staticValues = staticValues.View();
    request.rapidIteration = rapidIteration;
    request.rapidIterationValues = rapidIterationValues.View();
    request.trimAttributes = trimAttributes;
    request.ignoreParticleReadsForTrim = ignoreParticleReadsForTrim;
    request.compressAttributes = compressAttributes;
    request.optimize = optimize;
    return request;
}

} // namespace rocks

#endif
