#include "PlumeSystemSimStageChecks.h"
#include "PlumeCompilerAllocator.h"
#include "PlumeSystemEventChecks.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeParameterBinding.h>
#include <Plume/PlumeParameterBindings.h>
#include <Plume/PlumeResolvedBinding.h>
#include <Plume/PlumeResolvedParameterBinding.h>
#include <Plume/PlumeScriptRole.h>

namespace rocks::detail {

namespace {

// binding 타입 이름이다(UE NiagaraSimulationStageLocal 기본 binding 타입).
constexpr StringView SimCheckTypeBool = "bool";
constexpr StringView SimCheckTypeInt = "int";

// 묶음 반복 오류 이유다(InvalidSimStageLoop detail — 영어).
constexpr StringView SimLoopNotFound = "not found";
constexpr StringView SimLoopAmbiguous = "ambiguous";
constexpr StringView SimLoopEndBeforeStart = "end before start";
constexpr StringView SimLoopOverlap = "overlap";
constexpr StringView SimLoopCount = "loop count";
constexpr StringView SimLoopBinding = "binding";

// 단계 검사 메시지다(role SystemSpawn, emitter는 단계를 가진 이미터 — 처리기 검사와 같은 꼴).
Result<void> SimCheckAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                StringView subject, StringView detail, Guid emitter) noexcept {
    PlumeCompileMessage message(PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::SystemSpawn;
    message.emitter = emitter;
    if (!message.subject.TryAppend(subject) || !message.detail.TryAppend(detail) ||
        !result.messages.TryPushBack(Move(message))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 이름 글을 빌린다. 요청 pool 밖 이름은 InvalidArgument다(키와 같은 규칙 — 빈 글로 대신하지
// 않는다).
Result<NameLease> SimCheckNameText(const PlumeSystemCompileRequest& request, Name name) noexcept {
    auto lease = request.registry.Names().Acquire(name);
    if (!lease) {
        return Result<NameLease>::Failure(lease.Error() == ErrorCode::OutOfMemory
                                              ? ErrorCode::OutOfMemory
                                              : ErrorCode::InvalidArgument);
    }

    return lease;
}

// 단계 subject 글이다: 이름, 비면 id 글(RFC 9562 꼴).
Result<String> SimCheckStageSubject(const PlumeSystemCompileRequest& request,
                                    const PlumeSimulationStage& stage) noexcept {
    if (stage.name.IsNone()) {
        return TryFormat(PlumeCompilerAllocator(), "{}", stage.id);
    }

    auto lease = SimCheckNameText(request, stage.name);
    if (!lease) {
        return Result<String>::Failure(lease.Error());
    }

    String text(PlumeCompilerAllocator());
    if (!text.TryAssign(lease.Value().View())) {
        return Result<String>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<String>::Success(Move(text));
}

// 단계 메시지(subject 단계 글)를 더하고 valid를 거짓으로 둔다(Warning code 없음 — 모두 Error).
Result<void> SimCheckReportStage(const PlumeSystemCompileRequest& request,
                                 PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                                 const PlumeSimulationStage& stage, Guid emitter,
                                 bool& valid) noexcept {
    valid = false;
    auto subject = SimCheckStageSubject(request, stage);
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    return SimCheckAddMessage(result, code, subject.Value().View(), StringView(), emitter);
}

// 매개변수 binding이 받는 꼴인지 본다(입자가 아닌 이름, 타입 typeName — 8.32.4절 6항). 거짓이면
// 잘못된 binding이다. 오류: OutOfMemory.
Result<bool> SimCheckParameterBinding(const PlumeParameterBinding& binding, StringView typeName,
                                      StringView emitterName) noexcept {
    if (binding.type.View() != typeName) {
        return Result<bool>::Success(false);
    }

    PlumeResolvedParameterBinding resolved(PlumeCompilerAllocator());
    auto made = PlumeResolveParameterBinding(binding, emitterName, resolved);
    if (!made) {
        return made.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(made.Error())
                                                      : Result<bool>::Success(false);
    }

    return Result<bool>::Success(true);
}

// int 값 binding이 받는 꼴이고 기본값이 [0, maximum]인지 본다. 오류: OutOfMemory.
Result<bool> SimCheckCountBinding(const PlumeParameterBindingWithValue& binding, int32 maximum,
                                  StringView emitterName) noexcept {
    auto shape = SimCheckParameterBinding(binding.binding, SimCheckTypeInt, emitterName);
    if (!shape || !shape.Value()) {
        return shape;
    }

    auto value = PlumeReadBindingInt(binding);
    return Result<bool>::Success(value && value.Value() >= 0 && value.Value() <= maximum);
}

// thread 수 override binding이 받는 꼴이고 기본값이 int 하나인지 본다(값 범위는 static 값과 함께
// 단계 합성이 본다 — 8.32.4절 7항). 오류: OutOfMemory.
Result<bool> SimCheckThreadBinding(const PlumeParameterBindingWithValue& binding,
                                   StringView emitterName) noexcept {
    auto shape = SimCheckParameterBinding(binding.binding, SimCheckTypeInt, emitterName);
    if (!shape || !shape.Value()) {
        return shape;
    }

    return Result<bool>::Success(static_cast<bool>(PlumeReadBindingInt(binding)));
}

// 상태 반복 binding이 int 입자 속성인지 본다(8.32.4절 8항). 오류: OutOfMemory.
Result<bool> SimCheckStateBinding(const PlumeAttributeBinding& binding,
                                  StringView emitterName) noexcept {
    if (binding.type.View() != SimCheckTypeInt) {
        return Result<bool>::Success(false);
    }

    PlumeResolvedBinding resolved(PlumeCompilerAllocator());
    auto made =
        PlumeResolveBinding(binding, PlumeRendererSourceMode::Particles, emitterName, resolved);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    return Result<bool>::Success(resolved.bound && resolved.particle);
}

// 단계 값(enum·이름·binding)이 받는 꼴인지 본다. 오류: OutOfMemory, InvalidArgument(이름이 요청
// pool 밖).
Result<bool> SimCheckStageValues(const PlumeSystemCompileRequest& request,
                                 const PlumeSimulationStage& stage,
                                 StringView emitterName) noexcept {
    using Out = Result<bool>;
    if (stage.iterationSource > PlumeIterationSource::DirectSet ||
        stage.executeBehavior > PlumeSimStageExecuteBehavior::NotOnSimulationReset ||
        stage.directDispatchType > PlumeGpuDispatchType::Custom ||
        stage.directDispatchElementType > PlumeDirectDispatchElementType::NumGroups) {
        return Out::Success(false);
    }

    // UE 실행기는 DirectSet 단계의 Custom 차원에서 Fatal로 멈춘다(NiagaraGpuComputeDispatch.cpp
    // :1562–1575).
    if (stage.iterationSource == PlumeIterationSource::DirectSet &&
        stage.directDispatchType == PlumeGpuDispatchType::Custom) {
        return Out::Success(false);
    }

    if (!stage.name.IsNone()) {
        auto lease = SimCheckNameText(request, stage.name);
        if (!lease) {
            return Out::Failure(lease.Error());
        }

        if (EqualsIgnoringAsciiCase(lease.Value().View(), PlumeSimStageSpawnUpdateName)) {
            return Out::Success(false);
        }
    }

    // 상태 반복은 Particles 단계만 거른다(UE 셰이더도 Particles 단계에만 넣음).
    if (stage.particleIterationStateEnabled) {
        if (stage.iterationSource != PlumeIterationSource::Particles) {
            return Out::Success(false);
        }

        auto state = SimCheckStateBinding(stage.particleIterationStateBinding, emitterName);
        if (!state || !state.Value()) {
            return state;
        }
    }

    auto enabled = SimCheckParameterBinding(stage.enabledBinding, SimCheckTypeBool, emitterName);
    if (!enabled || !enabled.Value()) {
        return enabled;
    }

    auto iterations = SimCheckCountBinding(stage.numIterations, PlumeSimStageMaxCount, emitterName);
    if (!iterations || !iterations.Value()) {
        return iterations;
    }

    // 원소 수는 int 상한까지 받는다(음수만 막는다 — 0은 dispatch 없음).
    for (const PlumeParameterBindingWithValue* count :
         {&stage.elementCountX, &stage.elementCountY, &stage.elementCountZ}) {
        auto checked = SimCheckCountBinding(*count, NumericLimits<int32>::Max(), emitterName);
        if (!checked || !checked.Value()) {
            return checked;
        }
    }

    // thread 수 override는 DirectSet 단계만 쓴다(Particles 단계는 UE처럼 보지 않는다).
    if (stage.iterationSource == PlumeIterationSource::DirectSet &&
        stage.overrideGpuDispatchNumThreads) {
        for (const PlumeParameterBindingWithValue* threads :
             {&stage.overrideGpuDispatchNumThreadsX, &stage.overrideGpuDispatchNumThreadsY,
              &stage.overrideGpuDispatchNumThreadsZ}) {
            auto checked = SimCheckThreadBinding(*threads, emitterName);
            if (!checked || !checked.Value()) {
                return checked;
            }
        }
    }

    return Out::Success(true);
}

// 묶음 이름을 켜진 사용자 단계에서 찾는다. 찾으면 단계 번호(1부터), 못 찾으면 0, 둘 이상이면
// −1이다.
int32 SimLoopFindStage(Span<const Name> stageNames, Name name) noexcept {
    int32 found = 0;
    for (usize index = 0; index < stageNames.Size(); ++index) {
        if (stageNames[index] == name) {
            if (found != 0) {
                return -1;
            }

            found = static_cast<int32>(index) + 1;
        }
    }

    return found;
}

} // namespace

Result<void> PlumeBuildSimStageLoops(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                     Array<PlumeCompiledSimStageLoop>& out,
                                     PlumeSimStageLoopFailure& failure) noexcept {
    const PlumeSystemCompileEmitter& emitter = request.emitters[emitterIndex];
    out.Clear();
    failure = PlumeSimStageLoopFailure{};
    Array<Name> stageNames(PlumeCompilerAllocator());
    for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
        if (entry.stage != nullptr && entry.stage->enabled &&
            !stageNames.TryPushBack(entry.stage->name)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 단계마다 든 묶음 번호다(−1 = 묶음 밖, 0번 칸은 단계 0 — 늘 묶음 밖).
    const usize stageCount = stageNames.Size() + 1;
    Array<int32> perStage(PlumeCompilerAllocator());
    if (!perStage.TryResize(stageCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (int32& loop : perStage) {
        loop = -1;
    }

    // 묶음마다 풀린 수 binding 이름이다(쓰지 않는 묶음은 빈 글).
    Array<String> bindings(PlumeCompilerAllocator());
    const Span<const PlumeSimStageLoop> loops = emitter.simStageLoops;
    for (usize loopIndex = 0; loopIndex < loops.Size(); ++loopIndex) {
        if (!bindings.TryPushBack(String(PlumeCompilerAllocator()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const PlumeSimStageLoop& loop = loops[loopIndex];
        if (!loop.enabled || loop.stageNameStart.IsNone() || loop.stageNameEnd.IsNone()) {
            continue;
        }

        const int32 start = SimLoopFindStage(stageNames.View(), loop.stageNameStart);
        const int32 end = SimLoopFindStage(stageNames.View(), loop.stageNameEnd);
        StringView reason;
        if (start == 0 || end == 0) {
            reason = SimLoopNotFound;
        } else if (start < 0 || end < 0) {
            reason = SimLoopAmbiguous;
        } else if (end < start) {
            reason = SimLoopEndBeforeStart;
        } else if (loop.numLoops < 0 || loop.numLoops > PlumeSimStageMaxCount) {
            reason = SimLoopCount;
        } else {
            for (int32 stage = start; stage <= end && reason.IsEmpty(); ++stage) {
                if (perStage[static_cast<usize>(stage)] >= 0) {
                    reason = SimLoopOverlap;
                }

                perStage[static_cast<usize>(stage)] = static_cast<int32>(loopIndex);
            }
        }

        // 수 binding은 int 매개변수 이름이다(8.32.5절 — "Emitter."는 이미터 고유 이름으로 풀고
        // "Particles."는 받지 않는다).
        if (reason.IsEmpty() && !loop.numLoopsBinding.IsNone()) {
            auto lease = SimCheckNameText(request, loop.numLoopsBinding);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const PlumeParameterBinding binding(PlumeCompilerAllocator(), lease.Value().View(),
                                                SimCheckTypeInt);
            PlumeResolvedParameterBinding resolved(PlumeCompilerAllocator());
            auto made = PlumeResolveParameterBinding(binding, emitter.name, resolved);
            if (!made) {
                if (made.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(made.Error());
                }

                reason = SimLoopBinding;
            } else if (resolved.bound) {
                bindings[loopIndex] = Move(resolved.name);
            }
        }

        // UE처럼 첫 잘못에서 멈춘다(UE는 그 뒤 모든 묶음을 버리고 차례로 돎 — Plume은 오류,
        // PUD502).
        if (!reason.IsEmpty()) {
            out.Clear();
            failure.reason = reason;
            failure.subject = loop.stageNameStart;
            return Result<void>::Success();
        }
    }

    PlumeCompiledSimStageLoop current(PlumeCompilerAllocator());
    int32 currentLoop = -1;
    for (usize stage = 1; stage < stageCount; ++stage) {
        const int32 loopIndex = perStage[stage];
        if (loopIndex == currentLoop) {
            continue;
        }

        current.end = static_cast<uint32>(stage - 1);
        if (!out.TryPushBack(Move(current))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        current = PlumeCompiledSimStageLoop(PlumeCompilerAllocator());
        current.start = static_cast<uint32>(stage);
        if (loopIndex >= 0) {
            current.numLoops = loops[static_cast<usize>(loopIndex)].numLoops;
            if (!current.numLoopsBinding.TryAssign(
                    bindings[static_cast<usize>(loopIndex)].View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        currentLoop = loopIndex;
    }

    current.end = static_cast<uint32>(stageCount - 1);
    if (!out.TryPushBack(Move(current))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PlumeCheckSimStages(const PlumeSystemCompileRequest& request, usize emitterIndex,
                                 PlumeCompiledSystem& result, bool& valid) noexcept {
    const PlumeSystemCompileEmitter& emitter = request.emitters[emitterIndex];
    const Span<const PlumeSystemCompileSimStage> stages = emitter.simStages;

    // CPU 이미터는 단계를 돌리지 않는다(UE 5.8도 지원하지 않음 — PUD501).
    if (emitter.simTarget == PlumeSimTarget::Cpu) {
        for (const PlumeSystemCompileSimStage& entry : stages) {
            if (entry.stage != nullptr && entry.stage->enabled) {
                auto added = SimCheckReportStage(
                    request, result, PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu,
                    *entry.stage, emitter.id, valid);
                if (!added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    usize enabledCount = 0;
    for (usize index = 0; index < stages.Size(); ++index) {
        const PlumeSimulationStage* stage = stages[index].stage;
        if (stage == nullptr) {
            valid = false;
            auto added = SimCheckAddMessage(result, PlumeCompileMessageCode::InvalidNodeProperties,
                                            StringView(), StringView(), emitter.id);
            if (!added) {
                return added;
            }

            continue;
        }

        if (!stage->enabled) {
            continue;
        }

        ++enabledCount;
        // 한 그래프의 stageId 공간은 처리기와 같다(꺼진 단계도 출력 노드를 가진다).
        bool duplicate = false;
        for (usize earlier = 0; earlier < index; ++earlier) {
            duplicate = duplicate || (stages[earlier].stage != nullptr &&
                                      stages[earlier].stage->id == stage->id);
        }

        for (const PlumeSystemCompileEventHandler& handler : emitter.eventHandlers) {
            duplicate = duplicate || handler.id == stage->id;
        }

        if (stage->id == Guid() || duplicate) {
            valid = false;
            auto text = TryFormat(PlumeCompilerAllocator(), "{}", stage->id);
            if (!text) {
                return Result<void>::Failure(text.Error());
            }

            auto added = SimCheckAddMessage(result, PlumeCompileMessageCode::InvalidNodeProperties,
                                            text.Value().View(), StringView(), emitter.id);
            if (!added) {
                return added;
            }

            continue;
        }

        // 문서가 없는 활성 이미터는 이미터 검사가 이미 OutputNodeMissing을 냈다.
        if (emitter.document != nullptr) {
            auto checked =
                PlumeCheckStageOutput(request, *emitter.document, stages[index].output, stage->id,
                                      PlumeScriptRole::ParticleSimulationStage);
            if (!checked) {
                return Result<void>::Failure(checked.Error());
            }

            if (checked.Value().HasValue()) {
                auto added = SimCheckReportStage(request, result, *checked.Value(), *stage,
                                                 emitter.id, valid);
                if (!added) {
                    return added;
                }
            }
        }

        auto values = SimCheckStageValues(request, *stage, emitter.name);
        if (!values) {
            return Result<void>::Failure(values.Error());
        }

        if (!values.Value()) {
            auto added =
                SimCheckReportStage(request, result, PlumeCompileMessageCode::InvalidNodeProperties,
                                    *stage, emitter.id, valid);
            if (!added) {
                return added;
            }
        }

        if (stage->iterationSource == PlumeIterationSource::DataPort) {
            valid = false;
            auto added =
                stage->dataPort.IsEmpty()
                    ? SimCheckReportStage(request, result,
                                          PlumeCompileMessageCode::IterationPortMissing, *stage,
                                          emitter.id, valid)
                    : SimCheckAddMessage(result, PlumeCompileMessageCode::IterationPortUnsupported,
                                         stage->dataPort.View(), StringView(), emitter.id);
            if (!added) {
                return added;
            }
        }
    }

    if (enabledCount > PlumeSimStageMaxStages) {
        valid = false;
        auto added = SimCheckAddMessage(result, PlumeCompileMessageCode::TooManySimulationStages,
                                        emitter.name, StringView(), emitter.id);
        if (!added) {
            return added;
        }
    }

    Array<PlumeCompiledSimStageLoop> loops(PlumeCompilerAllocator());
    PlumeSimStageLoopFailure failure;
    if (auto built = PlumeBuildSimStageLoops(request, emitterIndex, loops, failure); !built) {
        return built;
    }

    if (failure.reason.IsEmpty()) {
        return Result<void>::Success();
    }

    valid = false;
    auto lease = SimCheckNameText(request, failure.subject);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    return SimCheckAddMessage(result, PlumeCompileMessageCode::InvalidSimStageLoop,
                              lease.Value().View(), failure.reason, emitter.id);
}

} // namespace rocks::detail
