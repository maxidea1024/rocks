#include "PlumeSystemGpuKernels.h"
#include "PlumeCompilerAllocator.h"

#include <Core/Move.h>
#include <Plume/PlumeGpuThreadSelect.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeSimTarget.h>
#include <PlumeCompiler/PlumeHlslBackend.h>

namespace rocks::detail {

namespace {

// script의 thread uniform 표를 out에 slot 오름차순으로 둔다(정규 꼴 — 형식 읽기가 엄격한
// 오름차순을 본다, 8.27.3절). spawn이 거짓이면(갱신) ExecutionCount만 넣는다.
Result<void> GpuKernelThreads(const PlumeCompiledScript& script, int32 emitter, bool spawn,
                              Array<PlumeGpuThreadUniform>& out) noexcept {
    out.Clear();
    const usize count = script.uniforms.Size();
    for (usize index = 0; index < count && index < script.uniformSources.Size(); ++index) {
        const PlumeCompiledUniform& uniform = script.uniforms[index];
        PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
        if (!PlumeSelectGpuThreadValue(script.uniformSources[index], uniform.slotCount, emitter,
                                       spawn, value)) {
            continue;
        }

        PlumeGpuThreadUniform entry;
        entry.slot = static_cast<uint16>(uniform.firstSlot);
        entry.value = value;
        if (!out.TryPushBack(entry)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 끼워 넣기 정렬(표는 많아야 다섯 칸).
        for (usize at = out.Size() - 1; at > 0 && out[at - 1].slot > out[at].slot; --at) {
            const PlumeGpuThreadUniform moved = out[at - 1];
            out[at - 1] = out[at];
            out[at] = moved;
        }
    }

    return Result<void>::Success();
}

Result<void> GpuKernelMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                              const PlumeSystemCompileEmitter& emitter) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::SystemSpawn;
    message.emitter = emitter.id;
    if (!message.subject.TryAppend(emitter.name) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PlumeComposeGpuKernels(const PlumeSystemCompileRequest& request,
                                    PlumeCompiledSystem& result) noexcept {
    for (usize index = 0; index < request.emitters.Size() && index < result.emitters.Size();
         ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        PlumeCompiledEmitter& slot = result.emitters[index];
        slot.hasGpuKernel = false;
        if (!emitter.enabled || emitter.simTarget != PlumeSimTarget::Gpu) {
            continue;
        }

        const int32 own = static_cast<int32>(index);
        if (auto spawn = GpuKernelThreads(slot.particleSpawn, own, true, slot.gpuSpawnThreads);
            !spawn) {
            return spawn;
        }

        if (auto update = GpuKernelThreads(slot.particleUpdate, own, false, slot.gpuUpdateThreads);
            !update) {
            return update;
        }

        PlumeGpuKernelRequest kernelRequest;
        kernelRequest.spawn = &slot.particleSpawn.ir;
        kernelRequest.update = &slot.particleUpdate.ir;
        kernelRequest.spawnThreadUniforms = slot.gpuSpawnThreads.View();
        kernelRequest.updateThreadUniforms = slot.gpuUpdateThreads.View();
        auto kernel = CompilePlumeIrToHlsl(kernelRequest);
        if (kernel) {
            slot.gpuKernel = Move(kernel.Value());
            slot.hasGpuKernel = true;
            // GPU 실행(PU9c) 전에는 런타임이 이 이미터를 Disabled로 둔다 — 편집기에 보이게 알린다
            // (8.27.1절 8항).
            if (auto warned = GpuKernelMessage(
                    result, PlumeCompileMessageCode::GpuSimulationNotAvailable, emitter);
                !warned) {
                return warned;
            }

            continue;
        }

        slot.gpuSpawnThreads.Clear();
        slot.gpuUpdateThreads.Clear();
        if (kernel.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const PlumeCompileMessageCode code = kernel.Error() == ErrorCode::Unsupported
                                                 ? PlumeCompileMessageCode::UnsupportedTarget
                                                 : PlumeCompileMessageCode::InternalError;
        if (auto added = GpuKernelMessage(result, code, emitter); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
