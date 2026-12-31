#include "PlumeSystemSimStages.h"
#include "PlumeCompilerAllocator.h"
#include "PlumeSystemSimStageChecks.h"

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeResolvedBinding.h>
#include <Plume/PlumeResolvedParameterBinding.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks::detail {

namespace {

// thread 수 상한이다(D3D11 상한 — 8.32.4절 7항, 기기 한도는 PU9c 실행기가 본다).
constexpr int64 SimStagesMaxThreadsXY = 1024;
constexpr int64 SimStagesMaxThreadsZ = 64;
constexpr int64 SimStagesMaxThreadsTotal = 1024;
// 차원 기본 thread 수다(UE NiagaraShader.h:204–214 — 8.32.8절).
constexpr uint32 SimStagesOneDThreads = 64;
constexpr uint32 SimStagesTwoDThreads = 8;
constexpr uint32 SimStagesThreeDThreads = 4;

// 단계 결과 정보 메시지다(role ParticleSimulationStage, 그 이미터).
Result<void> SimStagesAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                 StringView subject, Guid emitter) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::ParticleSimulationStage;
    message.emitter = emitter;
    if (!message.subject.TryAppend(subject) || !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 단계 subject 글이다: 이름, 비면 id 글(요청 검사와 같다).
Result<String> SimStagesSubject(const PlumeSystemCompileRequest& request,
                                const PlumeSimulationStage& stage) noexcept {
    if (stage.name.IsNone()) {
        return TryFormat(PlumeCompilerAllocator(), "{}", stage.id);
    }

    auto lease = request.registry.Names().Acquire(stage.name);
    if (!lease) {
        return Result<String>::Failure(lease.Error() == ErrorCode::OutOfMemory
                                           ? ErrorCode::OutOfMemory
                                           : ErrorCode::InvalidArgument);
    }

    String text(PlumeCompilerAllocator());
    if (!text.TryAssign(lease.Value().View())) {
        return Result<String>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<String>::Success(Move(text));
}

// 단계 이름 subject로 메시지를 더한다.
Result<void> SimStagesReportStage(const PlumeSystemCompileRequest& request,
                                  PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                  const PlumeSimulationStage& stage, Guid emitter) noexcept {
    auto subject = SimStagesSubject(request, stage);
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    return SimStagesAddMessage(result, code, subject.Value().View(), emitter);
}

// 검사 결과다: Ok면 값이 정해졌고, Reported면 그 메시지를 냈다.
enum class SimStagesOutcome : uint8 {
    Ok,
    Reported
};

// thread 수 binding 하나의 값이다(이름이 비면 기본값, 아니면 static 변수 — 8.32.4절 7항).
Result<SimStagesOutcome> SimStagesThreadValue(const PlumeSystemCompileRequest& request,
                                              const PlumeSimulationStage& stage,
                                              const PlumeParameterBindingWithValue& binding,
                                              StringView emitterName, Guid emitter,
                                              PlumeCompiledSystem& result, int64& value) noexcept {
    using Out = Result<SimStagesOutcome>;
    PlumeResolvedParameterBinding resolved(PlumeCompilerAllocator());
    if (auto made = PlumeResolveParameterBinding(binding.binding, emitterName, resolved); !made) {
        // 요청 검사가 DirectSet + override 단계의 binding 꼴을 막았다 — 할당 실패만 남는다.
        return Out::Failure(made.Error());
    }

    if (!resolved.bound) {
        auto fallback = PlumeReadBindingInt(binding);
        if (!fallback) {
            return Out::Failure(fallback.Error());
        }

        value = fallback.Value();
        return Out::Success(SimStagesOutcome::Ok);
    }

    for (const PlumeCompiledStaticVariable& variable : result.staticVariables) {
        if (!EqualsIgnoringAsciiCase(variable.name.View(), resolved.name.View())) {
            continue;
        }

        if (variable.type != PlumeTypes::Int) {
            auto added = SimStagesReportStage(
                request, result, PlumeCompileMessageCode::InvalidNodeProperties, stage, emitter);
            return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
        }

        value = variable.value;
        return Out::Success(SimStagesOutcome::Ok);
    }

    auto added = SimStagesAddMessage(result, PlumeCompileMessageCode::StageStaticBindingNotFound,
                                     resolved.name.View(), emitter);
    return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
}

// dispatch 차원·원소 뜻과 차원 기본 thread 수를 info에 둔다(8.32.8절 — override 값은 (나)).
void SimStagesDispatchShape(const PlumeSimulationStage& stage,
                            PlumeCompiledSimStageInfo& info) noexcept {
    info.dispatchType = PlumeGpuDispatchType::OneD;
    info.elementType = PlumeDirectDispatchElementType::NumThreads;
    info.threadX = SimStagesOneDThreads;
    info.threadY = 1;
    info.threadZ = 1;
    // Particles 단계는 override를 보지 않는다(UE도 Particles 단계에서 보지 않음).
    if (stage.iterationSource != PlumeIterationSource::DirectSet) {
        return;
    }

    info.dispatchType = stage.directDispatchType;
    info.elementType = stage.directDispatchElementType;
    if (stage.directDispatchType == PlumeGpuDispatchType::TwoD) {
        info.threadX = SimStagesTwoDThreads;
        info.threadY = SimStagesTwoDThreads;
    } else if (stage.directDispatchType == PlumeGpuDispatchType::ThreeD) {
        info.threadX = SimStagesThreeDThreads;
        info.threadY = SimStagesThreeDThreads;
        info.threadZ = SimStagesThreeDThreads;
    }
}

// DirectSet + override 단계의 thread 수를 info에 둔다(8.32.4절 7항). 받지 못하는 thread 수면
// 메시지를 내고 Reported다.
Result<SimStagesOutcome> SimStagesOverrideThreads(const PlumeSystemCompileRequest& request,
                                                  const PlumeSimulationStage& stage,
                                                  StringView emitterName, Guid emitter,
                                                  PlumeCompiledSystem& result,
                                                  PlumeCompiledSimStageInfo& info) noexcept {
    using Out = Result<SimStagesOutcome>;
    if (stage.iterationSource != PlumeIterationSource::DirectSet ||
        !stage.overrideGpuDispatchNumThreads) {
        return Out::Success(SimStagesOutcome::Ok);
    }

    int64 threads[3] = {};
    const PlumeParameterBindingWithValue* bindings[3] = {&stage.overrideGpuDispatchNumThreadsX,
                                                         &stage.overrideGpuDispatchNumThreadsY,
                                                         &stage.overrideGpuDispatchNumThreadsZ};
    bool reported = false;
    for (usize axis = 0; axis < 3; ++axis) {
        auto picked = SimStagesThreadValue(request, stage, *bindings[axis], emitterName, emitter,
                                           result, threads[axis]);
        if (!picked) {
            return Out::Failure(picked.Error());
        }

        reported = reported || picked.Value() == SimStagesOutcome::Reported;
    }

    if (reported) {
        return Out::Success(SimStagesOutcome::Reported);
    }

    const bool positive = threads[0] >= 1 && threads[1] >= 1 && threads[2] >= 1;
    const bool shaped = (stage.directDispatchType != PlumeGpuDispatchType::OneD ||
                         (threads[1] == 1 && threads[2] == 1)) &&
                        (stage.directDispatchType != PlumeGpuDispatchType::TwoD || threads[2] == 1);
    if (!positive || !shaped || threads[0] > SimStagesMaxThreadsXY ||
        threads[1] > SimStagesMaxThreadsXY || threads[2] > SimStagesMaxThreadsZ ||
        threads[0] * threads[1] * threads[2] > SimStagesMaxThreadsTotal) {
        auto added = SimStagesReportStage(
            request, result, PlumeCompileMessageCode::InvalidNodeProperties, stage, emitter);
        return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
    }

    info.threadX = static_cast<uint32>(threads[0]);
    info.threadY = static_cast<uint32>(threads[1]);
    info.threadZ = static_cast<uint32>(threads[2]);
    return Out::Success(SimStagesOutcome::Ok);
}

// binding 하나의 풀린 이름이다(묶이지 않으면 빈 글). 요청 검사가 꼴을 막았다(8.32.4절 6항) —
// 할당 실패만 남는다.
Result<void> SimStagesBindingName(const PlumeParameterBinding& binding, StringView emitterName,
                                  String& out) noexcept {
    out.Clear();
    PlumeResolvedParameterBinding resolved(PlumeCompilerAllocator());
    if (auto made = PlumeResolveParameterBinding(binding, emitterName, resolved); !made) {
        return made;
    }

    if (resolved.bound && !out.TryAssign(resolved.name.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 값 binding 하나의 기본값과 풀린 이름이다.
Result<void> SimStagesCount(const PlumeParameterBindingWithValue& binding, StringView emitterName,
                            int32& value, String& name) noexcept {
    auto read = PlumeReadBindingInt(binding);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    value = read.Value();
    return SimStagesBindingName(binding.binding, emitterName, name);
}

// 실행 조건·반복 수·원소 수 칸이다(8.32.9.2절). 원소 수는 DirectSet 차원이 쓰는 칸만 싣는다(정규
// 꼴 — 숨은 칸의 값이 결과에 남지 않는다).
Result<void> SimStagesValues(const PlumeSimulationStage& stage, StringView emitterName,
                             PlumeCompiledSimStageInfo& info) noexcept {
    if (auto enabled = SimStagesBindingName(stage.enabledBinding, emitterName, info.enabledBinding);
        !enabled) {
        return enabled;
    }

    if (auto iterations = SimStagesCount(stage.numIterations, emitterName, info.numIterations,
                                         info.numIterationsBinding);
        !iterations) {
        return iterations;
    }

    if (stage.iterationSource != PlumeIterationSource::DirectSet) {
        return Result<void>::Success();
    }

    if (auto x = SimStagesCount(stage.elementCountX, emitterName, info.elementCountX,
                                info.elementCountBindingX);
        !x) {
        return x;
    }

    if (stage.directDispatchType == PlumeGpuDispatchType::OneD) {
        return Result<void>::Success();
    }

    if (auto y = SimStagesCount(stage.elementCountY, emitterName, info.elementCountY,
                                info.elementCountBindingY);
        !y) {
        return y;
    }

    if (stage.directDispatchType != PlumeGpuDispatchType::ThreeD) {
        return Result<void>::Success();
    }

    return SimStagesCount(stage.elementCountZ, emitterName, info.elementCountZ,
                          info.elementCountBindingZ);
}

// 쓰기 정보와 부분 쓰기 변수 번호다(8.32.6절 단계 결과 정보). 쓴 속성이 layout에 없으면(컴파일러
// 결함) InternalError를 내고 Reported다.
Result<SimStagesOutcome> SimStagesWrites(const PlumeSystemCompileRequest& request,
                                         const PlumeSimulationStage& stage,
                                         const PlumeCompiledScript& script,
                                         const PlumeDataSetLayout& layout, bool readsOwnParticles,
                                         Guid emitter, PlumeCompiledSystem& result,
                                         PlumeCompiledSimStageInfo& info) noexcept {
    using Out = Result<SimStagesOutcome>;
    info.writesAlive = script.writesAlive;
    info.writesParticles = !script.attributesWritten.IsEmpty() || script.writesAlive;
    info.partialParticleUpdate = !stage.disablePartialParticleUpdate && info.writesParticles &&
                                 !info.writesAlive && !readsOwnParticles;
    info.setAttributes.Clear();
    if (!info.partialParticleUpdate) {
        return Out::Success(SimStagesOutcome::Ok);
    }

    for (const Name name : script.attributesWritten) {
        auto lease = request.registry.Names().Acquire(name);
        if (!lease) {
            return Out::Failure(lease.Error() == ErrorCode::OutOfMemory
                                    ? ErrorCode::OutOfMemory
                                    : ErrorCode::InvalidArgument);
        }

        // 쓴 속성은 모으기가 layout에 넣었다 — 없으면 컴파일러 결함이다.
        auto found = layout.FindVariable(lease.Value().View());
        if (!found) {
            info.setAttributes.Clear();
            auto added = SimStagesAddMessage(result, PlumeCompileMessageCode::InternalError,
                                             lease.Value().View(), emitter);
            return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
        }

        if (!info.setAttributes.TryPushBack(static_cast<uint16>(found.Value()))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 끼워 넣기 정렬(속성 수는 layout 변수 수 이하).
    for (usize next = 1; next < info.setAttributes.Size(); ++next) {
        for (usize at = next; at > 0 && info.setAttributes[at - 1] > info.setAttributes[at]; --at) {
            const uint16 moved = info.setAttributes[at - 1];
            info.setAttributes[at - 1] = info.setAttributes[at];
            info.setAttributes[at] = moved;
        }
    }

    return Out::Success(SimStagesOutcome::Ok);
}

// 상태 반복 정보다(8.32.4절 8항·8.32.6절). 받지 못하면 메시지를 내고 Reported다.
Result<SimStagesOutcome> SimStagesState(const PlumeSystemCompileRequest& request,
                                        const PlumeSimulationStage& stage,
                                        const PlumeDataSetLayout& layout, StringView emitterName,
                                        Guid emitter, PlumeCompiledSystem& result,
                                        PlumeCompiledSimStageInfo& info) noexcept {
    using Out = Result<SimStagesOutcome>;
    info.stateIteration = stage.particleIterationStateEnabled;
    if (!info.stateIteration) {
        return Out::Success(SimStagesOutcome::Ok);
    }

    PlumeResolvedBinding resolved(PlumeCompilerAllocator());
    if (auto made = PlumeResolveBinding(stage.particleIterationStateBinding,
                                        PlumeRendererSourceMode::Particles, emitterName, resolved);
        !made) {
        return Out::Failure(made.Error());
    }

    auto found = layout.FindVariable(resolved.parameterName.View());
    const bool usable = found && layout.Variable(found.Value()).type == PlumeTypes::Int &&
                        layout.Variable(found.Value()).int32Count == 1;
    if (!usable) {
        auto added =
            SimStagesAddMessage(result, PlumeCompileMessageCode::ParticleStateAttributeMissing,
                                resolved.parameterName.View(), emitter);
        return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
    }

    info.stateComponent = static_cast<int32>(layout.Variable(found.Value()).int32Start);
    info.stateMin = stage.particleIterationStateRange.x;
    info.stateMax = stage.particleIterationStateRange.y;
    // 죽이거나 부분 쓰기가 아닌 단계는 행이 옮겨 상태 범위를 지킬 수 없다(UE :4217–4226).
    if (info.writesParticles && !info.partialParticleUpdate) {
        auto added = SimStagesReportStage(request, result,
                                          PlumeCompileMessageCode::ParticleStateIterationInvalid,
                                          stage, emitter);
        return added ? Out::Success(SimStagesOutcome::Reported) : Out::Failure(added.Error());
    }

    return Out::Success(SimStagesOutcome::Ok);
}

} // namespace

Result<void> PlumeComposeSimStages(const PlumeSystemCompileRequest& request,
                                   Span<const uint8> readsOwnParticles,
                                   PlumeCompiledSystem& result) noexcept {
    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        PlumeCompiledEmitter& slot = result.emitters[index];
        slot.simStageInfos.Clear();
        slot.simStageLoops.Clear();
        if (!emitter.enabled || emitter.simTarget != PlumeSimTarget::Gpu) {
            continue;
        }

        // 오류 결과는 단계 스크립트가 비어 있거나 실패했다(켜진 단계 수와 다르면 결과 정보를
        // 만들지 않는다).
        usize enabledStages = 0;
        for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
            enabledStages += entry.stage != nullptr && entry.stage->enabled ? 1 : 0;
        }

        bool compiled = slot.simStageScripts.Size() == enabledStages;
        for (const PlumeCompiledScript& script : slot.simStageScripts) {
            compiled = compiled && script.succeeded;
        }

        if (!compiled) {
            continue;
        }

        // 묶음 구간(8.32.9.2절 — 단계가 없으면 한 구간). 요청 검사를 지났으므로 잘못이 나오면
        // 컴파일러 결함이다.
        PlumeSimStageLoopFailure failure;
        if (auto built = PlumeBuildSimStageLoops(request, index, slot.simStageLoops, failure);
            !built) {
            return built;
        }

        if (!failure.reason.IsEmpty()) {
            if (auto added = SimStagesAddMessage(result, PlumeCompileMessageCode::InternalError,
                                                 emitter.name, emitter.id);
                !added) {
                return added;
            }

            continue;
        }

        const bool readsOwn = index < readsOwnParticles.Size() && readsOwnParticles[index] != 0;
        usize scriptIndex = 0;
        for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
            if (entry.stage == nullptr || !entry.stage->enabled) {
                continue;
            }

            const PlumeSimulationStage& stage = *entry.stage;
            const PlumeCompiledScript& script = slot.simStageScripts[scriptIndex++];
            PlumeCompiledSimStageInfo info(PlumeCompilerAllocator());
            info.id = stage.id;
            if (!stage.name.IsNone()) {
                auto lease = request.registry.Names().Acquire(stage.name);
                if (!lease) {
                    return Result<void>::Failure(lease.Error() == ErrorCode::OutOfMemory
                                                     ? ErrorCode::OutOfMemory
                                                     : ErrorCode::InvalidArgument);
                }

                if (!info.name.TryAssign(lease.Value().View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
            info.source = stage.iterationSource;
            info.executeBehavior = stage.executeBehavior;
            SimStagesDispatchShape(stage, info);
            if (auto values = SimStagesValues(stage, emitter.name, info); !values) {
                return values;
            }

            auto writes = SimStagesWrites(request, stage, script, slot.particleLayout, readsOwn,
                                          emitter.id, result, info);
            if (!writes) {
                return Result<void>::Failure(writes.Error());
            }

            auto state = SimStagesState(request, stage, slot.particleLayout, emitter.name,
                                        emitter.id, result, info);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            if (!slot.simStageInfos.TryPushBack(Move(info))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeResolveSimStageThreads(const PlumeSystemCompileRequest& request,
                                         PlumeCompiledSystem& result) noexcept {
    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        PlumeCompiledEmitter& slot = result.emitters[index];
        usize infoIndex = 0;
        for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
            if (infoIndex >= slot.simStageInfos.Size()) {
                break;
            }

            if (entry.stage == nullptr || !entry.stage->enabled) {
                continue;
            }

            PlumeCompiledSimStageInfo& info = slot.simStageInfos[infoIndex++];
            auto threads = SimStagesOverrideThreads(request, *entry.stage, emitter.name,
                                                    emitter.id, result, info);
            if (!threads) {
                return Result<void>::Failure(threads.Error());
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
