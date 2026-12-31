#include "PlumeSystemGpuKernels.h"
#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"

#include <Core/Move.h>
#include <Plume/PlumeGpuThreadSelect.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortRegistry.h>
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

// 한 쪽(0 생성·1 갱신)의 포트 계획이다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 2·3항).
struct GpuKernelPortSide {
    GpuKernelPortSide() noexcept
        : externals(PlumeCompilerAllocator()), slots(PlumeCompilerAllocator()) {
    }

    // IR 외부 번호 차례 칸.
    Array<PlumeGpuKernelExternal> externals;
    // 포트 slot마다 GPU 함수를 부르면 그 GPU 서술, 아니면 null.
    Array<const PlumePortGpuDesc*> slots;
};

// 합성 결과다. Internal이면 specifier가 있는 GPU 함수 호출(등록이 막았어야 함)이다.
enum class GpuKernelPortOutcome : uint8 {
    Ready,
    Internal
};

// script 외부 함수마다 전역 포트 등록표에서 GPU 함수를 찾는다(8.28.2절 2항): 이름이 같고
// 함수 판이 functionVersion과 같으며 함수 대상에 Gpu가 있을 때 hlsl을 둔다. 없으면 빈 칸이다
// (백엔드가 Unsupported로 막는다).
Result<GpuKernelPortOutcome> GpuKernelFindExternals(const PlumeCompiledScript& script,
                                                    GpuKernelPortSide& side) noexcept {
    side.externals.Clear();
    if (!side.slots.TryResize(script.ports.Size())) {
        return Result<GpuKernelPortOutcome>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize slot = 0; slot < side.slots.Size(); ++slot) {
        side.slots[slot] = nullptr;
    }

    for (uint32 index = 0; index < script.externals.Size(); ++index) {
        const PlumeCompiledExternal& external = script.externals[index];
        PlumeGpuKernelExternal entry;
        // 이름 글은 IR 외부 선언이 가진다(두 표는 같은 번호 — 다르면 백엔드가 InvalidArgument).
        if (external.port < script.ports.Size() && index < script.ir.ExternalCount()) {
            const PlumeTypeId type = script.ports[external.port].type;
            const StringView name = script.ir.External(index).name;
            const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
            const PlumePortFunction* function = PlumePortRegistry::FindFunction(type, name);
            if (desc != nullptr && desc->gpu != nullptr && function != nullptr &&
                function->version == external.functionVersion &&
                HasAllPlumePortTargets(function->targets, PlumePortTargets::Gpu)) {
                for (const PlumePortGpuFunction& gpu : desc->gpu->functions) {
                    if (gpu.name == name) {
                        entry.hlsl = gpu.hlsl;
                    }
                }
            }

            if (!entry.hlsl.IsEmpty()) {
                if (!external.specifiers.IsEmpty()) {
                    return Result<GpuKernelPortOutcome>::Success(GpuKernelPortOutcome::Internal);
                }

                side.slots[external.port] = desc->gpu;
            }
        }

        if (!side.externals.TryPushBack(entry)) {
            return Result<GpuKernelPortOutcome>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<GpuKernelPortOutcome>::Success(GpuKernelPortOutcome::Ready);
}

// include를 byte 순·중복 없이 더한다(끼워 넣기).
Result<void> GpuKernelAddInclude(Array<StringView>& includes, StringView include) noexcept {
    usize at = 0;
    while (at < includes.Size() && StringView::CompareBytes(includes[at], include) < 0) {
        ++at;
    }

    if (at < includes.Size() && includes[at] == include) {
        return Result<void>::Success();
    }

    if (!includes.TryPushBack(include)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize moved = includes.Size() - 1; moved > at; --moved) {
        includes[moved] = includes[moved - 1];
    }

    includes[at] = include;
    return Result<void>::Success();
}

// 포트 칸을 배치한다(8.28.2절 3항 — 쪽 0 slot 오름차순 뒤 쪽 1, base는 0부터). 외부 칸의 base도
// 채운다. 돌려주는 값은 포트 word 합이다(한도 검사는 부르는 쪽).
Result<uint32> GpuKernelPlacePorts(const PlumeCompiledScript* const (&scripts)[2],
                                   GpuKernelPortSide (&sides)[2], Array<PlumeGpuKernelPort>& ports,
                                   Array<StringView>& includes) noexcept {
    ports.Clear();
    includes.Clear();
    uint32 words = 0;
    for (uint8 side = 0; side < 2; ++side) {
        for (usize slot = 0; slot < sides[side].slots.Size(); ++slot) {
            const PlumePortGpuDesc* gpu = sides[side].slots[slot];
            if (gpu == nullptr) {
                continue;
            }

            PlumeGpuKernelPort port;
            port.side = side;
            port.slot = static_cast<uint16>(slot);
            port.base = static_cast<uint16>(
                words > PlumeGpuKernelMaxPortWords ? PlumeGpuKernelMaxPortWords : words);
            port.words = gpu->words;
            words += gpu->words;
            if (!ports.TryPushBack(port)) {
                return Result<uint32>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto added = GpuKernelAddInclude(includes, gpu->include); !added) {
                return Result<uint32>::Failure(added.Error());
            }
        }

        const PlumeCompiledScript& script = *scripts[side];
        for (usize index = 0; index < sides[side].externals.Size(); ++index) {
            PlumeGpuKernelExternal& entry = sides[side].externals[index];
            if (entry.hlsl.IsEmpty()) {
                continue;
            }

            for (const PlumeGpuKernelPort& port : ports) {
                if (port.side == side && port.slot == script.externals[index].port) {
                    entry.base = port.base;
                }
            }
        }
    }

    return Result<uint32>::Success(words);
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

        // 포트 GPU 함수(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 2–4항).
        const PlumeCompiledScript* const scripts[2] = {&slot.particleSpawn, &slot.particleUpdate};
        GpuKernelPortSide sides[2];
        bool internal = false;
        for (usize side = 0; side < 2; ++side) {
            auto found = GpuKernelFindExternals(*scripts[side], sides[side]);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            internal = internal || found.Value() == GpuKernelPortOutcome::Internal;
        }

        Array<StringView> includes(PlumeCompilerAllocator());
        auto placed = internal ? Result<uint32>::Success(0)
                               : GpuKernelPlacePorts(scripts, sides, slot.gpuPorts, includes);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        if (internal || placed.Value() > PlumeGpuKernelMaxPortWords) {
            if (!internal) {
                Log::Error(LogPlumeCompiler,
                           "Plume GPU emitter {Emitter} uses {Words} port words, above the limit "
                           "{Limit}",
                           emitter.name, placed.Value(), PlumeGpuKernelMaxPortWords);
            }

            slot.gpuSpawnThreads.Clear();
            slot.gpuUpdateThreads.Clear();
            slot.gpuPorts.Clear();
            if (auto added = GpuKernelMessage(result,
                                              internal ? PlumeCompileMessageCode::InternalError
                                                       : PlumeCompileMessageCode::UnsupportedTarget,
                                              emitter);
                !added) {
                return added;
            }

            continue;
        }

        PlumeGpuKernelRequest kernelRequest;
        kernelRequest.spawn = &slot.particleSpawn.ir;
        kernelRequest.update = &slot.particleUpdate.ir;
        kernelRequest.spawnThreadUniforms = slot.gpuSpawnThreads.View();
        kernelRequest.updateThreadUniforms = slot.gpuUpdateThreads.View();
        kernelRequest.spawnExternals = sides[0].externals.View();
        kernelRequest.updateExternals = sides[1].externals.View();
        kernelRequest.includes = includes.View();
        kernelRequest.portWords = placed.Value();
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
        slot.gpuPorts.Clear();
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
