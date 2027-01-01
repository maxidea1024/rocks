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

// thread 표를 고르는 쪽이다(단계는 ExecutionCount와 단계 반복 정보 넷 — 08.32.7절).
enum class GpuKernelThreadSide : uint8 {
    Spawn,
    Update,
    Stage
};

// script의 thread uniform 표를 out에 slot 오름차순으로 둔다(정규 꼴 — 형식 읽기가 엄격한
// 오름차순을 본다, 8.27.3절). 갱신은 ExecutionCount만 넣는다.
Result<void> GpuKernelThreads(const PlumeCompiledScript& script, int32 emitter,
                              GpuKernelThreadSide side,
                              Array<PlumeGpuThreadUniform>& out) noexcept {
    out.Clear();
    const usize count = script.uniforms.Size();
    for (usize index = 0; index < count && index < script.uniformSources.Size(); ++index) {
        const PlumeCompiledUniform& uniform = script.uniforms[index];
        const PlumeUniformSource& source = script.uniformSources[index];
        PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
        const bool picked =
            side == GpuKernelThreadSide::Stage
                ? PlumeSelectGpuStageThreadValue(source, uniform.slotCount, emitter, value)
                : PlumeSelectGpuThreadValue(source, uniform.slotCount, emitter,
                                            side == GpuKernelThreadSide::Spawn, value);
        if (!picked) {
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

// 한 쪽(0 생성·1 갱신·1 + n 단계 n — 08.32.7절)의 포트
// 계획이다(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 2·3항).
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

// 포트 칸을 배치한다(8.28.2절 3항 — 쪽 번호 차례, 쪽 안은 slot 오름차순, base는 0부터). 외부
// 칸의 base도 채운다. 돌려주는 값은 포트 word 합이다(한도 검사는 부르는 쪽). scripts와 sides는
// 같은 쪽 번호 차례다(102쪽 이하 — 단계 100).
Result<uint32> GpuKernelPlacePorts(Span<const PlumeCompiledScript* const> scripts,
                                   Array<GpuKernelPortSide>& sides,
                                   Array<PlumeGpuKernelPort>& ports,
                                   Array<StringView>& includes) noexcept {
    ports.Clear();
    includes.Clear();
    uint32 words = 0;
    for (uint8 side = 0; side < sides.Size(); ++side) {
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

// 단계의 부분 쓰기 row 자리다(setAttributes 변수의 성분 — float 성분, int 성분, half 성분 차례로
// 오름차순, 8.32.7절). 변수 번호가 layout 밖이면 거짓(컴파일러 결함)이다.
Result<bool> GpuKernelPartialSlots(const PlumeDataSetLayout& layout,
                                   const PlumeCompiledSimStageInfo& info,
                                   Array<uint16>& out) noexcept {
    out.Clear();
    const uint32 floats = layout.FloatComponentCount();
    const uint32 ints = layout.Int32ComponentCount();
    const uint32 bases[3] = {0, floats, floats + ints};
    for (usize kind = 0; kind < 3; ++kind) {
        for (const uint16 index : info.setAttributes) {
            if (static_cast<int32>(index) >= layout.VariableCount()) {
                return Result<bool>::Success(false);
            }

            const PlumeDataSetVariable variable = layout.Variable(index);
            const uint32 start = kind == 0   ? variable.floatStart
                                 : kind == 1 ? variable.int32Start
                                             : variable.halfStart;
            const uint32 components = kind == 0   ? variable.floatCount
                                      : kind == 1 ? variable.int32Count
                                                  : variable.halfCount;
            for (uint32 component = 0; component < components; ++component) {
                if (!out.TryPushBack(static_cast<uint16>(bases[kind] + start + component))) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 변수 차례와 성분 차례가 다를 수 있어 정렬한다(끼워 넣기 — 성분 수는 작다).
    for (usize at = 1; at < out.Size(); ++at) {
        for (usize moved = at; moved > 0 && out[moved - 1] > out[moved]; --moved) {
            const uint16 swapped = out[moved - 1];
            out[moved - 1] = out[moved];
            out[moved] = swapped;
        }
    }

    return Result<bool>::Success(true);
}

// kernel을 만들지 못한 이미터의 표를 비운다.
void GpuKernelClear(PlumeCompiledEmitter& slot) noexcept {
    slot.gpuSpawnThreads.Clear();
    slot.gpuUpdateThreads.Clear();
    slot.gpuStageThreads.Clear();
    slot.gpuPorts.Clear();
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
        if (auto spawn = GpuKernelThreads(slot.particleSpawn, own, GpuKernelThreadSide::Spawn,
                                          slot.gpuSpawnThreads);
            !spawn) {
            return spawn;
        }

        if (auto update = GpuKernelThreads(slot.particleUpdate, own, GpuKernelThreadSide::Update,
                                           slot.gpuUpdateThreads);
            !update) {
            return update;
        }

        // 시뮬레이션 단계(08.32.7절): 결과에 Error가 없으면 (가)가 켜진 단계마다 정보를 채웠다.
        const usize stageCount = slot.simStageScripts.Size();
        bool internal = slot.simStageInfos.Size() != stageCount;
        if (internal) {
            Log::Error(LogPlumeCompiler,
                       "Plume GPU emitter {Emitter} has {Scripts} simulation stage scripts but "
                       "{Infos} stage infos",
                       emitter.name, stageCount, slot.simStageInfos.Size());
        }

        slot.gpuStageThreads.Clear();
        Array<Array<uint16>> partials(PlumeCompilerAllocator());
        for (usize stage = 0; !internal && stage < stageCount; ++stage) {
            Array<PlumeGpuThreadUniform> threads(PlumeCompilerAllocator());
            if (auto picked = GpuKernelThreads(slot.simStageScripts[stage], own,
                                               GpuKernelThreadSide::Stage, threads);
                !picked) {
                return picked;
            }

            Array<uint16> partial(PlumeCompilerAllocator());
            auto resolved =
                GpuKernelPartialSlots(slot.particleLayout, slot.simStageInfos[stage], partial);
            if (!resolved) {
                return Result<void>::Failure(resolved.Error());
            }

            if (!resolved.Value()) {
                Log::Error(LogPlumeCompiler,
                           "Plume GPU emitter {Emitter} simulation stage {Stage} writes a "
                           "variable outside the particle layout",
                           emitter.name, stage + 1);
                internal = true;
            }

            if (!slot.gpuStageThreads.TryPushBack(Move(threads)) ||
                !partials.TryPushBack(Move(partial))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 포트 GPU 함수(08.28-Pu9g1PortGpuFunctions.ko.md 8.28.2절 2–4항 — 단계 n은 쪽 1 + n).
        Array<const PlumeCompiledScript*> scripts(PlumeCompilerAllocator());
        Array<GpuKernelPortSide> sides(PlumeCompilerAllocator());
        if (!scripts.TryPushBack(&slot.particleSpawn) ||
            !scripts.TryPushBack(&slot.particleUpdate)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize stage = 0; stage < stageCount; ++stage) {
            if (!scripts.TryPushBack(&slot.simStageScripts[stage])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (usize side = 0; !internal && side < scripts.Size(); ++side) {
            if (!sides.TryPushBack(GpuKernelPortSide())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            auto found = GpuKernelFindExternals(*scripts[side], sides[side]);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            internal = internal || found.Value() == GpuKernelPortOutcome::Internal;
        }

        Array<StringView> includes(PlumeCompilerAllocator());
        auto placed = internal
                          ? Result<uint32>::Success(0)
                          : GpuKernelPlacePorts(scripts.View(), sides, slot.gpuPorts, includes);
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

            GpuKernelClear(slot);
            if (auto added = GpuKernelMessage(result,
                                              internal ? PlumeCompileMessageCode::InternalError
                                                       : PlumeCompileMessageCode::UnsupportedTarget,
                                              emitter);
                !added) {
                return added;
            }

            continue;
        }

        Array<PlumeGpuKernelStage> stages(PlumeCompilerAllocator());
        for (usize stage = 0; stage < stageCount; ++stage) {
            PlumeGpuKernelStage entry;
            entry.ir = &slot.simStageScripts[stage].ir;
            entry.threadUniforms = slot.gpuStageThreads[stage].View();
            entry.externals = sides[2 + stage].externals.View();
            entry.info = &slot.simStageInfos[stage];
            entry.partialSlots = partials[stage].View();
            if (!stages.TryPushBack(entry)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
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
        kernelRequest.stages = stages.View();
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

        GpuKernelClear(slot);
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
