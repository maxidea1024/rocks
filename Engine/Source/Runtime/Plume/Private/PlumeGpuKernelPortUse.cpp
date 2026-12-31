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
            // 쪽 0 생성, 1 갱신, n ≥ 2는 단계 스크립트 n − 2다(형식 읽기가 범위를 맞췄다).
            const PlumeCompiledScriptData* script = nullptr;
            if (port.side == 0) {
                script = &emitter.particleSpawn;
            } else if (port.side == 1) {
                script = &emitter.particleUpdate;
            } else if (static_cast<usize>(port.side) - 2 < emitter.simStageScripts.Size()) {
                script = &emitter.simStageScripts[static_cast<usize>(port.side) - 2];
            }

            if (script != nullptr && port.slot < script->ports.Size() &&
                script->ports[port.slot].source == source) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks::detail
