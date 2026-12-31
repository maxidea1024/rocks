#include "PlumeGpuKernelPortUse.h"

#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeCompiledGpuKernelData.h>
#include <Plume/PlumeCompiledPortData.h>
#include <Plume/PlumeCompiledScriptData.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeGpuKernelPort.h>

namespace rocks::detail {

bool PlumeGpuKernelUsesPortSource(const PlumeCompiledSystemData& compiled, uint32 source) noexcept {
    for (const PlumeCompiledEmitterData& emitter : compiled.emitters) {
        if (!emitter.hasGpuKernel) {
            continue;
        }

        for (const PlumeGpuKernelPort& port : emitter.gpuKernel.ports) {
            const PlumeCompiledScriptData& script =
                port.side == 0 ? emitter.particleSpawn : emitter.particleUpdate;
            if (port.slot < script.ports.Size() && script.ports[port.slot].source == source) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks::detail
