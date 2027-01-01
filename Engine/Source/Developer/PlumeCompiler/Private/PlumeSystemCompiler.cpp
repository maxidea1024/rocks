#include "PlumeCompilerAllocator.h"
#include "PlumeCompilerLog.h"
#include "PlumeCompileMessageRules.h"
#include "PlumeInterpolatedSpawnLink.h"
#include "PlumeSystemBindings.h"
#include "PlumeSystemEventChecks.h"
#include "PlumeSystemEvents.h"
#include "PlumeSystemGpuKernels.h"
#include "PlumeSystemPorts.h"
#include "PlumeSystemSimStageChecks.h"
#include "PlumeSystemSimStages.h"
#include "PlumeSystemStatics.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeEmitterNameRules.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeResolvedBinding.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCompiler/PlumeIrAttributeDependencies.h>
#include <PlumeCompiler/PlumeScriptCompiler.h>
#include <PlumeCompiler/PlumeStageEmitter.h>
#include <PlumeCompiler/PlumeSystemCompiler.h>

// 시스템 합성 입구다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md PU4e2).
// 이미터 검사, 속성 모으기, 컴파일 순서·메시지(PU4e2a), 다듬기·압축(PU4e2b), uniform 근원·즉시
// 상수·이미터 제어 결합(PU4e2c — PlumeSystemBindings).
namespace rocks {

namespace {

constexpr StringView SystemCompileUniqueIdName = "Particles.UniqueID";
constexpr StringView SystemCompileIdName = "Particles.ID";
// 보간 생성 link 실패 메시지의 subject다(08.18.3절 link 5).
constexpr StringView SystemCompileLinkSubject = "InterpolatedSpawn link";
// 수식 속성 이름 머리와 원 속성 이름 머리다(6.12.9절 — 다듬기의 수식 → 원 속성 규칙).
constexpr StringView SystemCompilePreviousPrefix = "Particles.Previous.";
constexpr StringView SystemCompileInitialPrefix = "Particles.Initial.";
constexpr StringView SystemCompileParticlesPrefix = "Particles.";
// 압축 예외 이름이다(UE ConvertFloatToHalf ConvertExceptions — 이름이 같거나 이름 + "."로 시작하면
// 압축하지 않는다, 대소문자 무시).
constexpr StringView SystemCompileHalfExceptions[] = {
    "Engine.InverseDeltaTime",
    "Engine.Time",
    "Engine.RealTime",
    "Engine.System.Age",
    "Engine.System.NumEmittersAlive",
    "Engine.System.NumEmitters",
    "Engine.System.RandomSeed",
    "Engine.System.NumTimeSteps",
    "Engine.System.TimeStepFraction",
    "Engine.System.NumParticles",
    "Engine.NumSystemInstances",
    "Engine.Emitter.NumParticles",
    "Engine.Emitter.TotalSpawnedParticles",
    "Particles.UniqueID",
    "Particles.ID",
    "Emitter.Age",
    "Emitter.RandomSeed",
    "Engine.Emitter.InstanceSeed",
    "Particles.Lifetime",
};
// 시스템 모으기의 단계 수(생성·갱신)와 입자 단계 번호다(처리기는 SystemCompileFirstHandler부터 —
// 08.21.3절).
constexpr usize SystemCompileInstanceStages = 2;
constexpr usize SystemCompileSpawnStage = 0;
constexpr usize SystemCompileUpdateStage = 1;
constexpr usize SystemCompileFirstHandler = 2;
// 다듬기 판정 실패(컴파일러 결함) 메시지의 subject다.
constexpr StringView SystemCompileTrimSubject = "attribute trimming";

// Error 메시지가 없는가.
bool SystemCompileNoErrors(const PlumeCompiledSystem& result) noexcept {
    for (const PlumeCompileMessage& message : result.messages) {
        if (message.severity == PlumeCompileSeverity::Error) {
            return false;
        }
    }

    return true;
}

// 합성 메시지다(06.12.11 PU4e5 — role SystemSpawn, emitter는 이미터 검사만 그 이미터).
bool SystemCompileAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                             StringView subject, Guid emitter = Guid()) noexcept {
    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::SystemSpawn;
    message.emitter = emitter;
    return message.subject.TryAppend(subject) && result.messages.TryPushBack(Move(message));
}

// 보간 생성 link 메시지다(role ParticleSpawnInterpolated, 그 이미터 — 08.18.3절). false는 할당
// 실패뿐이다.
bool SystemCompileLinkMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code,
                              Guid emitter) noexcept {
    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = PlumeScriptRole::ParticleSpawnInterpolated;
    message.emitter = emitter;
    return message.subject.TryAppend(SystemCompileLinkSubject) &&
           result.messages.TryPushBack(Move(message));
}

// link 실패 오류의 메시지다(한도 초과는 스크립트 크기, 나머지는 link 입력 결함).
PlumeCompileMessageCode SystemCompileLinkFailureCode(ErrorCode error) noexcept {
    return error == ErrorCode::CapacityExceeded ? PlumeCompileMessageCode::ScriptTooLarge
                                                : PlumeCompileMessageCode::InternalError;
}

// 단계 결과 메시지를 시스템 결과 끝에 복사한다. 입자 단계는 emitter에 그 이미터 id를 넣는다
// (단계 컴파일은 이미터를 모른다 — 06.12.11 PU4e5). false는 할당 실패뿐이다.
bool SystemCompileCopyMessages(const PlumeCompiledScript& compiled, PlumeCompiledSystem& result,
                               Guid emitter = Guid()) noexcept {
    for (const PlumeCompileMessage& source : compiled.messages) {
        if (!detail::PlumeAppendCompileMessage(source, result.messages)) {
            return false;
        }

        if (!(emitter == Guid())) {
            result.messages.Last().emitter = emitter;
        }
    }

    return true;
}

// 이미터 검사다(PU4e2 순서 1): 이름 꼴·겹침(PU4e1 — 비활성 포함), 활성 이미터의 문서 없음·Gpu·
// 이벤트 처리기(08.21.2절)·시뮬레이션 단계(08.32.4절). 오류가 있으면 valid가 거짓이다. 실패는
// OutOfMemory와 InvalidArgument(단계·묶음 이름이 요청 pool 밖)다.
Result<void> SystemCompileCheckEmitters(const PlumeSystemCompileRequest& request,
                                        PlumeCompiledSystem& result, bool& valid) noexcept {
    valid = true;
    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        if (!PlumeIsValidEmitterName(emitter.name)) {
            valid = false;
            if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::InvalidEmitterName,
                                         emitter.name, emitter.id)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        bool duplicate = false;
        for (usize earlier = 0; earlier < index; ++earlier) {
            duplicate = duplicate || request.emitters[earlier].id == emitter.id ||
                        EqualsIgnoringAsciiCase(request.emitters[earlier].name, emitter.name);
        }

        if (duplicate) {
            valid = false;
            if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::DuplicateEmitter,
                                         emitter.name, emitter.id)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!emitter.enabled) {
            continue;
        }

        if (emitter.document == nullptr) {
            valid = false;
            if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::OutputNodeMissing,
                                         emitter.name, emitter.id)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // GPU 이미터는 이벤트 처리기를 받지 않는다(UE와 같음 — 08.27.1절 1항). 이벤트 쓰기·포트
        // 호출은 kernel을 만들 때 백엔드가 막는다.
        if (emitter.simTarget != PlumeSimTarget::Cpu && !emitter.eventHandlers.IsEmpty()) {
            valid = false;
            if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::UnsupportedTarget,
                                         emitter.name, emitter.id)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (auto checked = detail::PlumeCheckEventHandlers(request, index, result, valid);
            !checked) {
            return checked;
        }

        if (auto checked = detail::PlumeCheckSimStages(request, index, result, valid); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

// 같은 이름 매개변수 검사다(PU4e4 리뷰 반영 — 키는 이름 순이라 같은 이름 원소의 입력 순서를
// 모른다): User 매개변수·static 값은 같은 이름, 굽기 즉시 상수 값은 같은 이름·타입이면
// DuplicateParameter다(uniform 때 값은 키에 없고 입히기가 요청마다 고른다). 오류가 있으면 valid가
// 거짓이다. false는 할당 실패뿐이다.
Result<void> SystemCompileCheckParameters(const PlumeSystemCompileRequest& request,
                                          PlumeCompiledSystem& result, bool& valid) noexcept {
    NamePool& names = request.registry.Names();
    // 이름 글을 얻지 못하면(등록표 pool의 이름이 아님 — 키와 같게 InvalidArgument, 할당 실패) 그
    // 오류다.
    ErrorCode failure = ErrorCode::OutOfMemory;
    const auto report = [&](Name name) noexcept {
        valid = false;
        auto lease = names.Acquire(name);
        if (!lease) {
            failure = lease.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                              : ErrorCode::InvalidArgument;
            if (failure == ErrorCode::InvalidArgument) {
                Log::Error(LogPlumeCompiler,
                           "Plume system compile request names a parameter outside the registry "
                           "name pool ({Error})",
                           ErrorCodeName(lease.Error()));
            }
        }

        return lease && SystemCompileAddMessage(result, PlumeCompileMessageCode::DuplicateParameter,
                                                lease.Value().View());
    };

    for (usize index = 0; index < request.userParameters.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (request.userParameters[earlier].name == request.userParameters[index].name) {
                if (!report(request.userParameters[index].name)) {
                    return Result<void>::Failure(failure);
                }

                break;
            }
        }
    }

    for (usize index = 0; index < request.staticValues.Size(); ++index) {
        for (usize earlier = 0; earlier < index; ++earlier) {
            if (request.staticValues[earlier].name == request.staticValues[index].name) {
                if (!report(request.staticValues[index].name)) {
                    return Result<void>::Failure(failure);
                }

                break;
            }
        }
    }

    if (request.rapidIteration) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < request.rapidIterationValues.Size(); ++index) {
        const PlumeCompileConstant& value = request.rapidIterationValues[index];
        for (usize earlier = 0; earlier < index; ++earlier) {
            const PlumeCompileConstant& other = request.rapidIterationValues[earlier];
            if (other.type == value.type && NameTextEquals(other.name, value.name)) {
                valid = false;
                if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::DuplicateParameter,
                                             value.name)) {
                    return Result<void>::Failure(failure);
                }

                break;
            }
        }
    }

    return Result<void>::Success();
}

// 시스템 단계 요청이다(시스템 그래프, slot 순서 이미터).
PlumeScriptCompileRequest SystemCompileStageRequest(const PlumeSystemCompileRequest& request,
                                                    Guid output, PlumeScriptRole role,
                                                    Span<const PlumeStageEmitter> emitters,
                                                    Span<const PlumeScriptAttribute> attributes,
                                                    bool optimize) noexcept {
    PlumeScriptCompileRequest stage{request.document, request.registry};
    stage.outputNode = output;
    stage.role = role;
    stage.attributes = attributes;
    stage.staticValues = request.staticValues;
    stage.scripts = request.scripts;
    stage.collections = request.collections;
    stage.emitters = emitters;
    stage.rapidIteration = request.rapidIteration;
    stage.rapidIterationValues = request.rapidIterationValues;
    stage.optimize = optimize;
    return stage;
}

// 입자 단계 요청이다(이미터 그래프, 이미터 이름·표지).
PlumeScriptCompileRequest SystemCompileParticleRequest(const PlumeSystemCompileRequest& request,
                                                       const PlumeSystemCompileEmitter& emitter,
                                                       Guid output, PlumeScriptRole role,
                                                       Span<const PlumeScriptAttribute> attributes,
                                                       Span<const PlumeScriptAttribute> discarded,
                                                       bool optimize) noexcept {
    PlumeScriptCompileRequest stage{*emitter.document, request.registry};
    stage.outputNode = output;
    stage.role = role;
    stage.target = emitter.simTarget;
    stage.attributes = attributes;
    stage.discardedAttributes = discarded;
    stage.staticValues = request.staticValues;
    stage.scripts = request.scripts;
    stage.collections = request.collections;
    stage.emitterName = emitter.name;
    stage.localSpace = emitter.localSpace;
    stage.determinism = emitter.determinism;
    stage.interpolatedSpawn =
        emitter.interpolatedSpawn != PlumeInterpolatedSpawnMode::NoInterpolation;
    stage.rapidIteration = request.rapidIteration;
    stage.rapidIterationValues = request.rapidIterationValues;
    stage.optimize = optimize;
    return stage;
}

// 갱신 모으기 결과의 attributesMissing을 missing에 남기고(같은 이름은 처음 것 — 아는 속성도:
// 갱신이 먼저 읽고 나중에 쓰는 속성의 생성 기본값) 그중 아직 속성이 아닌 것을 attributes에
// 더한다(SystemCompileGatherWritten — 6.12.13절 PU4f1b). 오류는 할당 실패뿐이다.
Result<void> SystemCompileGatherMissing(const PlumeCompiledScript& compiled,
                                        Array<PlumeScriptAttribute>& attributes,
                                        Array<PlumeMissingAttribute>& missing) noexcept {
    for (const PlumeMissingAttribute& entry : compiled.attributesMissing) {
        bool kept = false;
        for (const PlumeMissingAttribute& earlier : missing) {
            kept = kept || earlier.name == entry.name;
        }

        if (!kept) {
            PlumeMissingAttribute copy(detail::PlumeCompilerAllocator());
            copy.name = entry.name;
            copy.type = entry.type;
            copy.immediate = entry.immediate;
            copy.hasPin = entry.hasPin;
            if (!copy.bindings.TryAppend(entry.bindings.View()) ||
                !copy.defaultValue.TryAppend(entry.defaultValue.View()) ||
                !missing.TryPushBack(Move(copy))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        bool known = false;
        for (const PlumeScriptAttribute& attribute : attributes) {
            known = known || attribute.name == entry.name;
        }

        if (!known && !attributes.TryPushBack(PlumeScriptAttribute{entry.name, entry.type})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 모으기 컴파일(attributes 없이) 결과의 쓴 속성을 attributes에 더한다(이미 있는 이름은 그대로 —
// 타입 충돌은 최종 컴파일이 알린다). 쓴 속성이 layout에 없으면(컴파일러 결함) InternalError
// 메시지다. missing이 있으면(입자 모으기) 갱신이 쓰기보다 먼저 읽은 속성(attributesMissing)의
// 생성 기본값을 missing에 남기고 모르는 이름은 속성에 더한다(6.12.13절 PU4f1b). 오류는 할당
// 실패뿐이다.
Result<void> SystemCompileGatherWritten(NamePool& names, const PlumeCompiledScript& compiled,
                                        Array<PlumeScriptAttribute>& attributes,
                                        Array<PlumeMissingAttribute>* missing,
                                        PlumeCompiledSystem& result) noexcept {
    for (const Name& name : compiled.attributesWritten) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : attributes) {
            known = known || attribute.name == name;
        }

        if (known) {
            continue;
        }

        auto lease = names.Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        // attributes 없는 컴파일의 layout은 쓴 속성 전부다.
        auto found = compiled.particleLayout.FindVariable(lease.Value().View());
        if (!found) {
            if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::InternalError,
                                         lease.Value().View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        const PlumeScriptAttribute attribute{name,
                                             compiled.particleLayout.Variable(found.Value()).type};
        if (!attributes.TryPushBack(attribute)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 읽은 Particles.Initial.X는 원 속성 타입으로 더한다(생성이 커밋한다 — UE 초기값 처리). 원
    // 속성을 아직 모르면 다음 바퀴에 더한다.
    for (const Name& name : compiled.attributesRead) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : attributes) {
            known = known || attribute.name == name;
        }

        auto lease = names.Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const StringView text = lease.Value().View();
        if (known || !text.StartsWith(SystemCompileInitialPrefix)) {
            continue;
        }

        StringBuilder<> sourceText(detail::PlumeCompilerAllocator());
        const usize prefix = SystemCompileInitialPrefix.ByteCount();
        if (!sourceText.TryAppend(SystemCompileParticlesPrefix) ||
            !sourceText.TryAppend(text.SliceBytes(prefix, text.ByteCount() - prefix))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto source = names.TryFind(sourceText.View());
        if (!source) {
            continue;
        }

        for (const PlumeScriptAttribute& attribute : attributes) {
            if (attribute.name == source.Value()) {
                if (!attributes.TryPushBack(PlumeScriptAttribute{name, attribute.type})) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                break;
            }
        }
    }

    return missing != nullptr ? SystemCompileGatherMissing(compiled, attributes, *missing)
                              : Result<void>::Success();
}

// text 속성이 없으면 type으로 더한다. 오류는 할당 실패뿐이다.
Result<void> SystemCompileEnsure(NamePool& names, StringView text, PlumeTypeId type,
                                 Array<PlumeScriptAttribute>& attributes) noexcept {
    auto name = names.TryIntern(text);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    for (const PlumeScriptAttribute& attribute : attributes) {
        if (attribute.name == name.Value()) {
            return Result<void>::Success();
        }
    }

    if (!attributes.TryPushBack(PlumeScriptAttribute{name.Value(), type})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 이름 글 순(byte 순)으로 정렬한다.
Result<void> SystemCompileSort(NamePool& names, Array<PlumeScriptAttribute>& attributes) noexcept {
    for (usize index = 1; index < attributes.Size(); ++index) {
        const PlumeScriptAttribute key = attributes[index];
        auto keyLease = names.Acquire(key.name);
        if (!keyLease) {
            return Result<void>::Failure(keyLease.Error());
        }

        usize slot = index;
        while (slot > 0) {
            auto lease = names.Acquire(attributes[slot - 1].name);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (StringView::CompareBytes(lease.Value().View(), keyLease.Value().View()) <= 0) {
                break;
            }

            attributes[slot] = attributes[slot - 1];
            --slot;
        }

        attributes[slot] = key;
    }

    return Result<void>::Success();
}

// 결과 layout을 attributes 순서로 만든다. 더할 수 없는 속성(타입·겹침)은 단계 컴파일에 Error가
// 있으면 그 컴파일이 이미 알렸으므로 건너뛰고, Error가 없으면 컴파일러 결함이라 InternalError(속성
// 이름)를 더한다. 오류는 할당 실패뿐이다.
Result<void> SystemCompileLayout(NamePool& names, Span<const PlumeScriptAttribute> attributes,
                                 PlumeDataSetLayout& layout, PlumeCompiledSystem& result) noexcept {
    for (const PlumeScriptAttribute& attribute : attributes) {
        auto lease = names.Acquire(attribute.name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto added = layout.AddVariable(lease.Value().View(), attribute.storageType.IsValid()
                                                                  ? attribute.storageType
                                                                  : attribute.type);
        if (!added && added.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!added && SystemCompileNoErrors(result) &&
            !SystemCompileAddMessage(result, PlumeCompileMessageCode::InternalError,
                                     lease.Value().View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 남길 속성 씨앗 하나를 표지한다(입자 속성에 없는 이름은 무시 — UE도 이름만 넘긴다).
void SystemCompileSeed(Span<const PlumeScriptAttribute> particles, Name name,
                       Array<uint8>& kept) noexcept {
    for (usize index = 0; index < particles.Size(); ++index) {
        if (particles[index].name == name) {
            kept[index] = 1;
        }
    }
}

// 켜진 상태 반복 단계의 상태 속성을 남긴다(단계 kernel이 행마다 읽어 거른다 — 08.32.6절, 스크립트
// IR에는 읽기가 없다). 오류는 할당 실패뿐이다.
Result<void> SystemCompileSeedStageStates(NamePool& names, const PlumeSystemCompileEmitter& emitter,
                                          Span<const PlumeScriptAttribute> particles,
                                          Array<uint8>& kept) noexcept {
    for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
        if (entry.stage == nullptr || !entry.stage->enabled ||
            !entry.stage->particleIterationStateEnabled) {
            continue;
        }

        PlumeResolvedBinding resolved(detail::PlumeCompilerAllocator());
        if (auto made =
                PlumeResolveBinding(entry.stage->particleIterationStateBinding,
                                    PlumeRendererSourceMode::Particles, emitter.name, resolved);
            !made) {
            return Result<void>::Failure(made.Error());
        }

        // 입자 속성이 아닌 binding은 요청 검사가 막았다.
        if (!resolved.bound || !resolved.particle) {
            continue;
        }

        auto name = names.TryIntern(resolved.parameterName.View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        SystemCompileSeed(particles, name.Value(), kept);
    }

    return Result<void>::Success();
}

// 남은 수식 속성(Particles.Previous.X·Particles.Initial.X)의 원 속성 X를 남긴다. 더했으면 grew가
// 참이다. 오류는 할당 실패뿐이다.
Result<void> SystemCompileKeepSources(const PlumeDataSetLayout& layout, Array<uint8>& kept,
                                      bool& grew) noexcept {
    for (int32 index = 0; index < layout.VariableCount(); ++index) {
        if (kept[static_cast<usize>(index)] == 0) {
            continue;
        }

        const StringView text = layout.Variable(index).name;
        usize prefix = 0;
        if (text.StartsWith(SystemCompilePreviousPrefix)) {
            prefix = SystemCompilePreviousPrefix.ByteCount();
        } else if (text.StartsWith(SystemCompileInitialPrefix)) {
            prefix = SystemCompileInitialPrefix.ByteCount();
        } else {
            continue;
        }

        StringBuilder<> source(detail::PlumeCompilerAllocator());
        if (!source.TryAppend(SystemCompileParticlesPrefix) ||
            !source.TryAppend(text.SliceBytes(prefix, text.ByteCount() - prefix))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto found = layout.FindVariable(source.View());
        if (found && kept[static_cast<usize>(found.Value())] == 0) {
            kept[static_cast<usize>(found.Value())] = 1;
            grew = true;
        }
    }

    return Result<void>::Success();
}

// 압축 저장 타입이다(UE ConvertFloatToHalf 표 — 바꾸지 않는 타입이면 무효).
PlumeTypeId SystemCompileHalfOf(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Float) {
        return PlumeTypes::Half;
    }

    if (type == PlumeTypes::Vec2) {
        return PlumeTypes::HalfVec2;
    }

    if (type == PlumeTypes::Vec3) {
        return PlumeTypes::HalfVec3;
    }

    if (type == PlumeTypes::Vec4 || type == PlumeTypes::Color || type == PlumeTypes::Quat) {
        return PlumeTypes::HalfVec4;
    }

    return PlumeTypeId();
}

// 압축 예외 이름과 부분 이름이 맞는가(UE SearchArrayForPartialNameMatch — 같거나 예외 + "."로
// 시작).
bool SystemCompileHalfException(StringView text) noexcept {
    for (const StringView exception : SystemCompileHalfExceptions) {
        if (EqualsIgnoringAsciiCase(text, exception)) {
            return true;
        }

        if (text.ByteCount() > exception.ByteCount() && text.StartsWith(exception) &&
            text.Data()[exception.ByteCount()] == '.') {
            return true;
        }
    }

    return false;
}

// 압축이다(PU4e2b — UE ConvertFloatToHalf): 입자 속성의 float 계열을 half 저장 타입으로 둔다.
// 예외 이름(부분 이름)과 Previous 수식 속성의 원 이름이 예외인 것은 두지 않는다(Initial은 원
// 이름으로 보지 않는다 — UE). 바꾼 것이 있으면 참이다. 오류는 할당 실패뿐이다.
Result<bool> SystemCompileCompress(NamePool& names,
                                   Array<PlumeScriptAttribute>& attributes) noexcept {
    bool changed = false;
    for (PlumeScriptAttribute& attribute : attributes) {
        const PlumeTypeId storage = SystemCompileHalfOf(attribute.type);
        if (!storage.IsValid()) {
            continue;
        }

        auto lease = names.Acquire(attribute.name);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        const StringView text = lease.Value().View();
        if (SystemCompileHalfException(text)) {
            continue;
        }

        if (text.StartsWith(SystemCompilePreviousPrefix)) {
            StringBuilder<> source(detail::PlumeCompilerAllocator());
            const usize prefix = SystemCompilePreviousPrefix.ByteCount();
            if (!source.TryAppend(SystemCompileParticlesPrefix) ||
                !source.TryAppend(text.SliceBytes(prefix, text.ByteCount() - prefix))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            if (SystemCompileHalfException(source.View())) {
                continue;
            }
        }

        attribute.storageType = storage;
        changed = true;
    }

    return Result<bool>::Success(changed);
}

// 다듬기 판정이다(PU4e2b — 06.12.11 다듬기 1–4). 단계 4의 두 입자 스크립트 IR에서 남길 속성을
// 정해 kept(순서 유지)와 discarded(이름 순 — particles가 이름 순)에 나눈다. 버릴 것이 없으면
// false다. 오류는 할당 실패와 IR·layout 불일치(InvalidArgument — 컴파일러 결함)다.
Result<bool> SystemCompileTrim(NamePool& names, const PlumeSystemCompileEmitter& emitter,
                               const PlumeCompiledEmitter& slot,
                               Span<const PlumeScriptAttribute> particles,
                               Array<PlumeScriptAttribute>& kept,
                               Array<PlumeScriptAttribute>& discarded) noexcept {
    const PlumeDataSetLayout& layout = slot.particleSpawn.particleLayout;
    if (static_cast<usize>(layout.VariableCount()) != particles.Size()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint8> flags(detail::PlumeCompilerAllocator());
    if (!flags.TryResize(particles.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& flag : flags) {
        flag = 0;
    }

    // 씨앗: UniqueID, 영속 ID면 ID(UE AttributesToPreserve 고정 둘), 보존 목록, 렌더러 binding.
    for (const StringView fixed : {SystemCompileUniqueIdName, SystemCompileIdName}) {
        if (fixed == SystemCompileIdName && !emitter.persistentIds) {
            continue;
        }

        auto name = names.TryIntern(fixed);
        if (!name) {
            return Result<bool>::Failure(name.Error());
        }

        SystemCompileSeed(particles, name.Value(), flags);
    }

    for (const Span<const Name> list : {emitter.attributesToPreserve, emitter.rendererAttributes}) {
        for (const Name name : list) {
            SystemCompileSeed(particles, name, flags);
        }
    }

    if (auto states = SystemCompileSeedStageStates(names, emitter, particles, flags); !states) {
        return Result<bool>::Failure(states.Error());
    }

    // 처리기 스크립트의 읽기·쓰기도 남길 속성을 정한다(08.21.3절 속성 합치기).
    Array<const PlumeIrScript*> scripts(detail::PlumeCompilerAllocator());
    if (!scripts.TryPushBack(&slot.particleSpawn.ir) ||
        !scripts.TryPushBack(&slot.particleUpdate.ir)) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PlumeCompiledScript& handler : slot.eventHandlerScripts) {
        if (!scripts.TryPushBack(&handler.ir)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 시뮬레이션 단계 스크립트도 같다(UE 다듬기는 단계를 포함한 모든 입자 스크립트를 본다).
    for (const PlumeCompiledScript& simStage : slot.simStageScripts) {
        if (!scripts.TryPushBack(&simStage.ir)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    bool grew = true;
    while (grew) {
        if (auto marked = MarkPlumeIrAttributeDependencies(scripts.View(), layout, flags.View());
            !marked) {
            return Result<bool>::Failure(marked.Error());
        }

        grew = false;
        if (auto sources = SystemCompileKeepSources(layout, flags, grew); !sources) {
            return Result<bool>::Failure(sources.Error());
        }
    }

    bool trimmed = false;
    for (usize index = 0; index < particles.Size(); ++index) {
        const bool keep = flags[index] != 0;
        trimmed = trimmed || !keep;
        if (keep ? !kept.TryPushBack(particles[index]) : !discarded.TryPushBack(particles[index])) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<bool>::Success(trimmed);
}

// 포트 원소 목록에 ReadsOwnerEmitterAttributes class 원소가 있는가(9.15.6절). emitter가 None이
// 아니면 그 이미터 틀이 만든 원소(sourceEmitter — 시스템 스크립트에 합쳐진 이미터 단계)만 본다.
bool SystemCompilePortsReadOwnAttributes(Span<const PlumeCompiledPort> ports,
                                         Name emitter) noexcept {
    for (const PlumeCompiledPort& port : ports) {
        if (!emitter.IsNone() && !(port.sourceEmitter == emitter)) {
            continue;
        }

        const PlumePortClassDesc* described = PlumePortRegistry::Find(port.type);
        if (described != nullptr &&
            HasPlumePortClassFlag(described->classFlags,
                                  PlumePortClassFlags::ReadsOwnerEmitterAttributes)) {
            return true;
        }
    }

    return false;
}

// 이미터 그래프 전체(이미터 생성·갱신 단계, 입자 생성·갱신, 이벤트 처리기, 시뮬레이션 단계)가 자기
// 속성을 읽는 포트를 쓰는가다(UE HasInternalAttributeReads(Owner == Provider) — 9.15.6절, 다듬기를
// 막는다).
bool SystemCompileReadsOwnAttributes(const PlumeCompiledSystem& result,
                                     const PlumeCompiledEmitter& slot, Name emitter) noexcept {
    if (SystemCompilePortsReadOwnAttributes(slot.particleSpawn.ports.View(), Name()) ||
        SystemCompilePortsReadOwnAttributes(slot.particleUpdate.ports.View(), Name())) {
        return true;
    }

    for (const PlumeCompiledScript& handler : slot.eventHandlerScripts) {
        if (SystemCompilePortsReadOwnAttributes(handler.ports.View(), Name())) {
            return true;
        }
    }

    for (const PlumeCompiledScript& simStage : slot.simStageScripts) {
        if (SystemCompilePortsReadOwnAttributes(simStage.ports.View(), Name())) {
            return true;
        }
    }

    return !emitter.IsNone() &&
           (SystemCompilePortsReadOwnAttributes(result.systemSpawn.ports.View(), emitter) ||
            SystemCompilePortsReadOwnAttributes(result.systemUpdate.ports.View(), emitter));
}

// 입자 스크립트(생성·갱신·이벤트 처리기)가 이벤트를 쓰는가다(06.12.11절 다듬기 5항 — UE
// TrimAttributes는 입자 스크립트 묶음에 AdditionalDataSetWrites가 있으면 다듬지 않는다: 이벤트
// 쓰기의 변수 연결을 보지 않기 때문이다). 요청 ignoreParticleReadsForTrim과 상관없다.
bool SystemCompileWritesEvents(const PlumeCompiledEmitter& slot) noexcept {
    if (!slot.particleSpawn.eventsWritten.IsEmpty() ||
        !slot.particleUpdate.eventsWritten.IsEmpty()) {
        return true;
    }

    for (const PlumeCompiledScript& handler : slot.eventHandlerScripts) {
        if (!handler.eventsWritten.IsEmpty()) {
            return true;
        }
    }

    return false;
}

// 렌더러가 읽는 이전 값 속성(rendererPreviousAttributes — Particles.Previous.X)마다 원본
// Particles.X가 모은 속성에 있으면 원본 타입으로 더하고 이름 순으로 다시 정렬한다(10.12.4절 합성 —
// UE bFoundSource, 없으면 더하지 않아 렌더러는 기본값을 읽는다). 더한 속성은 생성·갱신이 커밋한다.
// 오류는 할당 실패뿐이다.
Result<void> SystemCompileAddRendererPrevious(NamePool& names, Span<const Name> previous,
                                              Array<PlumeScriptAttribute>& attributes) noexcept {
    bool added = false;
    for (const Name name : previous) {
        bool known = false;
        for (const PlumeScriptAttribute& attribute : attributes) {
            known = known || attribute.name == name;
        }

        auto lease = names.Acquire(name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const StringView text = lease.Value().View();
        if (known || !text.StartsWith(SystemCompilePreviousPrefix)) {
            continue;
        }

        StringBuilder<> sourceText(detail::PlumeCompilerAllocator());
        const usize prefix = SystemCompilePreviousPrefix.ByteCount();
        if (!sourceText.TryAppend(SystemCompileParticlesPrefix) ||
            !sourceText.TryAppend(text.SliceBytes(prefix, text.ByteCount() - prefix))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto source = names.TryFind(sourceText.View());
        if (!source) {
            continue;
        }

        for (const PlumeScriptAttribute& attribute : attributes) {
            if (attribute.name == source.Value()) {
                if (!attributes.TryPushBack(PlumeScriptAttribute{name, attribute.type})) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                added = true;
                break;
            }
        }
    }

    return added ? SystemCompileSort(names, attributes) : Result<void>::Success();
}

// 단계들(0 생성, 1 갱신, 입자면 2부터 처리기 — 08.21.3절)을 지금까지 모은 attributes로 컴파일해
// 쓴 속성을 더하고, 더 늘지 않을 때까지 되풀이한 뒤 이름 순으로 정렬한다(PU4e2 순서 2·3 —
// 메시지는 버린다). 한 번만 모으면 갱신이 읽는 생성 쓰기 속성(예: Previous.Age의 원본 Age)이 없어
// 그 읽기가 오류 값이 되고, 그 값에 매인 다른 쓰기가 빠진다(UE는 모든 스크립트의 맵 이력 쓰기를
// 모은다). attributes는 늘기만 하므로 끝난다. missing이 있으면 입자 모으기다(갱신·처리기만 읽는
// 속성도 모은다 — 6.12.13절 PU4f1b). makeRequest의 셋째 인자는 같은 바퀴 생성 컴파일의 사슬 쓰기
// 속성이다(갱신·처리기 요청 spawnWrittenAttributes — 06.12.20절 PUD116 규칙 7).
template <typename MakeRequest>
Result<void> SystemCompileGather(NamePool& names, MakeRequest makeRequest, usize stages,
                                 Array<PlumeScriptAttribute>& attributes,
                                 Array<PlumeMissingAttribute>* missing,
                                 PlumeCompiledSystem& result) noexcept {
    Array<Name> chained(detail::PlumeCompilerAllocator());
    while (true) {
        const usize before = attributes.Size();
        for (usize stage = 0; stage < stages; ++stage) {
            const bool spawn = stage == 0;
            auto gathered =
                CompilePlumeScript(makeRequest(stage, attributes.View(), chained.View()));
            if (!gathered) {
                return Result<void>::Failure(gathered.Error());
            }

            if (spawn) {
                chained.Clear();
                if (!chained.TryAppend(gathered.Value().attributesChainWritten.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (auto added = SystemCompileGatherWritten(names, gathered.Value(), attributes,
                                                        missing, result);
                !added) {
                return added;
            }
        }

        if (attributes.Size() == before) {
            break;
        }
    }

    return SystemCompileSort(names, attributes);
}

} // namespace

Result<PlumeCompiledSystem> CompilePlumeSystem(const PlumeSystemCompileRequest& request) noexcept {
    using Out = Result<PlumeCompiledSystem>;
    Allocator& allocator = detail::PlumeCompilerAllocator();
    NamePool& names = request.registry.Names();
    PlumeCompiledSystem result;
    for (const PlumeSystemCompileEmitter& emitter : request.emitters) {
        PlumeCompiledEmitter slot;
        slot.id = emitter.id;
        slot.enabled = emitter.enabled;
        slot.persistentIds = emitter.persistentIds;
        if (!slot.name.TryAppend(emitter.name) || !result.emitters.TryPushBack(Move(slot))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    bool valid = true;
    if (auto checked = SystemCompileCheckEmitters(request, result, valid); !checked) {
        return Out::Failure(checked.Error());
    }

    if (auto checked = SystemCompileCheckParameters(request, result, valid); !checked) {
        return Out::Failure(checked.Error());
    }

    if (!valid) {
        return Out::Success(Move(result));
    }

    Array<PlumeStageEmitter> stageEmitters(allocator);
    for (const PlumeSystemCompileEmitter& emitter : request.emitters) {
        PlumeStageEmitter stage;
        stage.id = emitter.id;
        stage.name = emitter.name;
        stage.enabled = emitter.enabled;
        stage.document = emitter.document;
        stage.spawnOutput = emitter.emitterSpawnOutput;
        stage.updateOutput = emitter.emitterUpdateOutput;
        stage.localSpace = emitter.localSpace;
        stage.determinism = emitter.determinism;
        stage.interpolatedSpawn =
            emitter.interpolatedSpawn != PlumeInterpolatedSpawnMode::NoInterpolation;
        if (!stageEmitters.TryPushBack(stage)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 인스턴스 속성 모으기 → 시스템 생성·갱신 컴파일.
    Array<PlumeScriptAttribute> instance(allocator);
    const auto systemRequest = [&](bool spawn, Span<const PlumeScriptAttribute> attributes,
                                   bool optimize) noexcept {
        return SystemCompileStageRequest(
            request, spawn ? request.spawnOutput : request.updateOutput,
            spawn ? PlumeScriptRole::SystemSpawn : PlumeScriptRole::SystemUpdate,
            stageEmitters.View(), attributes, optimize);
    };
    if (auto gathered = SystemCompileGather(
            names,
            [&](usize stage, Span<const PlumeScriptAttribute> attributes,
                Span<const Name>) noexcept { return systemRequest(stage == 0, attributes, false); },
            SystemCompileInstanceStages, instance, nullptr, result);
        !gathered) {
        return Out::Failure(gathered.Error());
    }

    for (const bool spawn : {true, false}) {
        auto compiled = CompilePlumeScript(systemRequest(spawn, instance.View(), request.optimize));
        if (!compiled) {
            return Out::Failure(compiled.Error());
        }

        if (!SystemCompileCopyMessages(compiled.Value(), result)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        (spawn ? result.systemSpawn : result.systemUpdate) = Move(compiled.Value());
    }

    if (auto built = SystemCompileLayout(names, instance.View(), result.instanceLayout, result);
        !built) {
        return Out::Failure(built.Error());
    }

    // 보간 이미터의 Update 문맥 갱신(link 입력 — 결합 뒤 link가 쓴다, slot 번호마다).
    Array<PlumeCompiledScript> linkUpdates(allocator);
    if (!linkUpdates.TryResize(request.emitters.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    // slot마다 그 이미터 입자를 포트가 읽는가다(단계 부분 쓰기 — 08.32.6절 PUD506).
    Array<uint8> readsOwnParticles(allocator);
    if (!readsOwnParticles.TryResize(request.emitters.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& reads : readsOwnParticles) {
        reads = 0;
    }

    // 이미터마다 입자 속성 모으기 → 입자 생성·갱신 컴파일(slot 순서).
    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        if (!emitter.enabled) {
            continue;
        }

        // 갱신만 읽는 속성의 기본값이다(모으기가 채우고 입자 생성 커밋이 쓴다 — 6.12.13절 PU4f1b).
        Array<PlumeMissingAttribute> missing(allocator);
        // 켜진 시뮬레이션 단계다(요청 검사가 CPU 이미터의 켜진 단계를 막았다 — 08.32.6절).
        Array<const PlumeSystemCompileSimStage*> simStages(allocator);
        for (const PlumeSystemCompileSimStage& entry : emitter.simStages) {
            if (entry.stage != nullptr && entry.stage->enabled && !simStages.TryPushBack(&entry)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 단계 번호는 0 생성, 1 갱신, 2부터 처리기(요청 차례 — 08.21.3절), 그 뒤 켜진 시뮬레이션
        // 단계다. 갱신·처리기·시뮬레이션 단계 요청은 생성 컴파일의 사슬 쓰기 속성을
        // 받는다(06.12.20절 PUD116 규칙 7).
        const usize firstSimStage = SystemCompileFirstHandler + emitter.eventHandlers.Size();
        const usize stages = firstSimStage + simStages.Size();
        const auto particleRequest = [&](usize stageIndex,
                                         Span<const PlumeScriptAttribute> attributes,
                                         Span<const PlumeScriptAttribute> discarded,
                                         Span<const Name> spawnWritten, bool optimize) noexcept {
            const bool spawn = stageIndex == SystemCompileSpawnStage;
            const PlumeSystemCompileSimStage* simStage =
                stageIndex >= firstSimStage ? simStages[stageIndex - firstSimStage] : nullptr;
            const PlumeSystemCompileEventHandler* handler =
                stageIndex >= SystemCompileFirstHandler && simStage == nullptr
                    ? &emitter.eventHandlers[stageIndex - SystemCompileFirstHandler]
                    : nullptr;
            const Guid output = simStage != nullptr  ? simStage->output
                                : handler != nullptr ? handler->output
                                : spawn              ? emitter.particleSpawnOutput
                                                     : emitter.particleUpdateOutput;
            const PlumeScriptRole role = simStage != nullptr
                                             ? PlumeScriptRole::ParticleSimulationStage
                                         : handler != nullptr ? PlumeScriptRole::ParticleEvent
                                         : spawn              ? PlumeScriptRole::ParticleSpawn
                                                              : PlumeScriptRole::ParticleUpdate;
            PlumeScriptCompileRequest stage = SystemCompileParticleRequest(
                request, emitter, output, role, attributes, discarded, optimize);
            stage.missingDefaults = missing.View();
            if (!spawn) {
                stage.spawnWrittenAttributes = spawnWritten;
            }

            if (handler != nullptr) {
                stage.eventSpawn = handler->mode == PlumeScriptExecutionMode::SpawnedParticles;
                stage.updateInitialValues = handler->updateInitialValues;
                stage.eventName = handler->sourceEventName;
                // 없는 원천은 요청 검사가 막았다 — 음수는 비활성 원천이다(결과 원천 slot -1).
                stage.eventSourceDisabled =
                    detail::PlumeEventSourceSlot(request, index, *handler) < 0;
            }

            if (simStage != nullptr) {
                stage.stageSource = simStage->stage->iterationSource;
            }

            return stage;
        };
        // UE는 Particles.UniqueID를 늘 넣고, 영속 ID면 Particles.ID를 넣는다(모으기 앞 — ID 읽기가
        // PersistentIdsRequired 오류 값이 되지 않게).
        Array<PlumeScriptAttribute> particles(allocator);
        if (auto ensured =
                SystemCompileEnsure(names, SystemCompileUniqueIdName, PlumeTypes::Int, particles);
            !ensured) {
            return Out::Failure(ensured.Error());
        }

        if (emitter.persistentIds) {
            if (auto ensured =
                    SystemCompileEnsure(names, SystemCompileIdName, PlumeTypes::Id, particles);
                !ensured) {
                return Out::Failure(ensured.Error());
            }
        }

        if (auto gathered = SystemCompileGather(
                names,
                [&](usize stageIndex, Span<const PlumeScriptAttribute> attributes,
                    Span<const Name> spawnWritten) noexcept {
                    PlumeScriptCompileRequest stage =
                        particleRequest(stageIndex, attributes, Span<const PlumeScriptAttribute>(),
                                        spawnWritten, false);
                    stage.deferMissingAttributes = true;
                    return stage;
                },
                stages, particles, &missing, result);
            !gathered) {
            return Out::Failure(gathered.Error());
        }

        if (auto previous = SystemCompileAddRendererPrevious(
                names, emitter.rendererPreviousAttributes, particles);
            !previous) {
            return Out::Failure(previous.Error());
        }

        PlumeCompiledEmitter& slot = result.emitters[index];
        slot.eventHandlerScripts.Clear();
        if (!slot.eventHandlerScripts.TryResize(emitter.eventHandlers.Size())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        slot.simStageScripts.Clear();
        if (!slot.simStageScripts.TryResize(simStages.Size())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        const auto compileParticles =
            [&](Span<const PlumeScriptAttribute> discarded) noexcept -> Result<void> {
            for (usize stageIndex = 0; stageIndex < stages; ++stageIndex) {
                // 생성이 먼저라 갱신·처리기는 생성 결과의 사슬 쓰기 속성을 받는다.
                auto compiled = CompilePlumeScript(particleRequest(
                    stageIndex, particles.View(), discarded,
                    slot.particleSpawn.attributesChainWritten.View(), request.optimize));
                if (!compiled) {
                    return Result<void>::Failure(compiled.Error());
                }

                PlumeCompiledScript& target =
                    stageIndex == SystemCompileSpawnStage    ? slot.particleSpawn
                    : stageIndex == SystemCompileUpdateStage ? slot.particleUpdate
                    : stageIndex >= firstSimStage
                        ? slot.simStageScripts[stageIndex - firstSimStage]
                        : slot.eventHandlerScripts[stageIndex - SystemCompileFirstHandler];
                target = Move(compiled.Value());
            }

            return Result<void>::Success();
        };
        // 입자 단계가 모두 성공했는가(다듬기·압축은 그때만 — 오류가 있으면 그대로).
        const auto particlesSucceeded = [&]() noexcept {
            bool succeeded = slot.particleSpawn.succeeded && slot.particleUpdate.succeeded;
            for (const PlumeCompiledScript& handler : slot.eventHandlerScripts) {
                succeeded = succeeded && handler.succeeded;
            }

            for (const PlumeCompiledScript& simStage : slot.simStageScripts) {
                succeeded = succeeded && simStage.succeeded;
            }

            return succeeded;
        };
        if (auto compiled = compileParticles(Span<const PlumeScriptAttribute>()); !compiled) {
            return Out::Failure(compiled.Error());
        }

        // 다듬기(입자 생성·갱신·처리기 스크립트가 모두 성공했을 때만 — 오류가 있으면 그대로).
        bool recompile = false;
        Array<PlumeScriptAttribute> discarded(allocator);
        // 이벤트를 쓰는 이미터(06.12.11절 다듬기 5항), 자기 속성을 읽는 포트(Export — 9.15.6절)를
        // 쓰는 이미터와 쿠킹이 포트 읽기를 알린 이미터(attributesReadByPorts — 9.16.6절)는 다듬지
        // 않는다(포트 둘은 요청 ignoreParticleReadsForTrim이면 보지 않는다). 다듬지 않은 까닭은
        // 결과에 남기지 않는다.
        bool trimBlocked = request.trimAttributes && SystemCompileWritesEvents(slot);
        if (request.trimAttributes && !trimBlocked && !request.ignoreParticleReadsForTrim) {
            auto emitterName = names.TryIntern(emitter.name);
            if (!emitterName) {
                return Out::Failure(emitterName.Error());
            }

            trimBlocked = emitter.attributesReadByPorts ||
                          SystemCompileReadsOwnAttributes(result, slot, emitterName.Value());
        }

        if (request.trimAttributes && !trimBlocked && particlesSucceeded()) {
            Array<PlumeScriptAttribute> kept(allocator);
            auto trimmed =
                SystemCompileTrim(names, emitter, slot, particles.View(), kept, discarded);
            if (!trimmed && trimmed.Error() == ErrorCode::OutOfMemory) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }

            if (!trimmed) {
                // IR·layout 불일치는 컴파일러 결함이다(다듬지 않고 알린다).
                discarded.Clear();
                if (!SystemCompileAddMessage(result, PlumeCompileMessageCode::InternalError,
                                             SystemCompileTrimSubject)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }
            } else if (trimmed.Value()) {
                particles = Move(kept);
                recompile = true;
                for (const PlumeScriptAttribute& attribute : discarded) {
                    if (!slot.trimmedAttributes.TryPushBack(attribute.name)) {
                        return Out::Failure(ErrorCode::OutOfMemory);
                    }
                }
            } else {
                discarded.Clear();
            }
        }

        // 압축(다듬은 뒤, 입자 생성·갱신·처리기 스크립트가 모두 성공했을 때만).
        if (request.compressAttributes && particlesSucceeded()) {
            auto compressed = SystemCompileCompress(names, particles);
            if (!compressed) {
                return Out::Failure(compressed.Error());
            }

            recompile = recompile || compressed.Value();
        }

        if (recompile) {
            if (auto compiled = compileParticles(discarded.View()); !compiled) {
                return Out::Failure(compiled.Error());
            }
        }

        // 보간 생성(08.18.3절 컴파일 차례 2·3): 마지막 None 컴파일과 같은 입력으로 link 입력 둘을
        // 컴파일한다. Spawn 문맥 생성이 slot 입자 생성(과 그 메시지)을 대신하고, Update 문맥
        // 갱신의 메시지는 버린다(None 갱신과 성공 여부가 다르면 link 자리 결함).
        if (emitter.interpolatedSpawn != PlumeInterpolatedSpawnMode::NoInterpolation) {
            PlumeScriptCompileRequest spawnStage =
                particleRequest(SystemCompileSpawnStage, particles.View(), discarded.View(),
                                Span<const Name>(), request.optimize);
            spawnStage.spawnLink = PlumeSpawnLink::Spawn;
            PlumeScriptCompileRequest updateStage =
                particleRequest(SystemCompileUpdateStage, particles.View(), discarded.View(),
                                slot.particleSpawn.attributesChainWritten.View(), request.optimize);
            updateStage.spawnLink = PlumeSpawnLink::Update;
            auto linkSpawn = CompilePlumeScript(spawnStage);
            if (!linkSpawn) {
                return Out::Failure(linkSpawn.Error());
            }

            auto linkUpdate = CompilePlumeScript(updateStage);
            if (!linkUpdate) {
                return Out::Failure(linkUpdate.Error());
            }

            if (linkUpdate.Value().succeeded != slot.particleUpdate.succeeded &&
                !SystemCompileLinkMessage(result, PlumeCompileMessageCode::InternalError,
                                          emitter.id)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }

            // 생성·갱신이 같은 이벤트를 쓰면 link 전에 막는다(08.21.3절 — Error라 결과가 실패해
            // 아래 link 차례가 돌지 않는다).
            if (auto checked = detail::PlumeCheckLinkEventWrites(
                    names, linkSpawn.Value(), linkUpdate.Value(), emitter.id, result);
                !checked) {
                return Out::Failure(checked.Error());
            }

            slot.particleSpawn = Move(linkSpawn.Value());
            linkUpdates[index] = Move(linkUpdate.Value());
        }

        if (!SystemCompileCopyMessages(slot.particleSpawn, result, emitter.id) ||
            !SystemCompileCopyMessages(slot.particleUpdate, result, emitter.id)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        for (const PlumeCompiledScript& handler : slot.eventHandlerScripts) {
            if (!SystemCompileCopyMessages(handler, result, emitter.id)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const PlumeCompiledScript& simStage : slot.simStageScripts) {
            if (!SystemCompileCopyMessages(simStage, result, emitter.id)) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!slot.simStageScripts.IsEmpty()) {
            bool readsOwn = emitter.attributesReadByPorts;
            if (!readsOwn) {
                auto emitterName = names.TryIntern(emitter.name);
                if (!emitterName) {
                    return Out::Failure(emitterName.Error());
                }

                readsOwn = SystemCompileReadsOwnAttributes(result, slot, emitterName.Value());
            }

            readsOwnParticles[index] = readsOwn ? 1 : 0;
        }

        slot.particleLayout.SetRequiresPersistentIds(emitter.persistentIds);
        slot.particleLayout.SetSimTarget(emitter.simTarget);
        if (auto built = SystemCompileLayout(names, particles.View(), slot.particleLayout, result);
            !built) {
            return Out::Failure(built.Error());
        }
    }

    // 시뮬레이션 단계 결과 정보 (가)(08.32.7절 PUD514): kernel이 단계 쓰기·상태 반복을 쓰므로 결합
    // 앞이다. thread 수 binding은 static 합치기 뒤 (나)가 정한다.
    if (auto simStages = detail::PlumeComposeSimStages(request, readsOwnParticles.View(), result);
        !simStages) {
        return Out::Failure(simStages.Error());
    }

    // 결합은 모든 단계가 성공했을 때만 한다(오류 결과의 스크립트는 비어 있다).
    if (SystemCompileNoErrors(result)) {
        if (auto bound = plume_compiler_detail::BindPlumeSystem(request, result); !bound) {
            return Out::Failure(bound.Error());
        }

        // 보간 생성 link(08.18.3절 컴파일 차례 4·5): Update 문맥 갱신을 결합하고 slot 입자 생성과
        // 잇는다. 결합이 오류(TypeMismatch 등)를 냈으면 실패한 결과라 link하지 않는다(link
        // InternalError가 진단을 흐리지 않게).
        const bool linkable = SystemCompileNoErrors(result);
        for (usize index = 0; linkable && index < request.emitters.Size(); ++index) {
            const PlumeSystemCompileEmitter& emitter = request.emitters[index];
            if (!emitter.enabled ||
                emitter.interpolatedSpawn == PlumeInterpolatedSpawnMode::NoInterpolation) {
                continue;
            }

            PlumeCompiledScript& update = linkUpdates[index];
            if (auto bound = plume_compiler_detail::BindPlumeLinkInput(
                    request, update, static_cast<int32>(index), emitter.id, result);
                !bound) {
                return Out::Failure(bound.Error());
            }

            auto linked = plume_compiler_detail::PlumeLinkInterpolatedSpawn(
                result.emitters[index].particleSpawn, update, emitter.interpolatedSpawn,
                static_cast<int32>(index), request.optimize, names);
            if (!linked) {
                if (linked.Error() == ErrorCode::OutOfMemory) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }

                Log::Error(LogPlumeCompiler,
                           "Plume interpolated spawn link failed for emitter {Emitter}: {Error}",
                           emitter.name, ErrorCodeName(linked.Error()));
                if (!SystemCompileLinkMessage(result, SystemCompileLinkFailureCode(linked.Error()),
                                              emitter.id)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        // GPU kernel(08.27.1절 3항): 결합·link가 끝나 IR과 uniform 근원이 정해진 뒤 만든다.
        if (SystemCompileNoErrors(result)) {
            if (auto kernels = detail::PlumeComposeGpuKernels(request, result); !kernels) {
                return Out::Failure(kernels.Error());
            }
        }
    }

    // 포트 합성(09.8.8절): Node 원소 owner를 시스템·이미터 문서로 바꾸고 근원을 푼다(9.9.2절).
    if (auto ports = detail::PlumeComposePorts(request, names, result); !ports) {
        return Out::Failure(ports.Error());
    }

    // 이벤트 합치기(08.21.3절): 입자 단계가 성공한 이미터의 생성기(보간 생성은 link 결과 번호 —
    // link하지 못했으면 건너뛴다), 처리기 원천·layout, 이미터 실행 순서.
    Array<uint8> composed(allocator);
    if (!composed.TryResize(request.emitters.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < request.emitters.Size(); ++index) {
        composed[index] = 0;
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        const PlumeCompiledEmitter& slot = result.emitters[index];
        const bool linked =
            emitter.interpolatedSpawn == PlumeInterpolatedSpawnMode::NoInterpolation ||
            slot.particleSpawn.role == PlumeScriptRole::ParticleSpawnInterpolated;
        if (!emitter.enabled || !slot.particleSpawn.succeeded || !slot.particleUpdate.succeeded ||
            !linked) {
            continue;
        }

        if (auto generators = detail::PlumeComposeEventGenerators(names, index, result);
            !generators) {
            return Out::Failure(generators.Error());
        }

        composed[index] = 1;
    }

    if (auto handlers = detail::PlumeComposeEventHandlers(request, composed.View(), result);
        !handlers) {
        return Out::Failure(handlers.Error());
    }

    if (auto ordered = detail::PlumeComputeEmitterOrder(request, result); !ordered) {
        return Out::Failure(ordered.Error());
    }

    // 시스템 단계 static 변수 기록(10.17.2절 — Mesh LOD binding이 읽는다).
    if (auto statics = detail::PlumeComposeStaticVariables(names, result); !statics) {
        return Out::Failure(statics.Error());
    }

    // 시뮬레이션 단계 thread 수 (나)(08.32.4절 7항 — static thread 수 binding이 위 기록을 읽는다).
    if (auto threads = detail::PlumeResolveSimStageThreads(request, result); !threads) {
        return Out::Failure(threads.Error());
    }

    // 즉시 상수 값 메시지는 끝에 둔다(캐시 컴파일이 값을 입히며 끝에 붙이는 차례와 같다 —
    // 06.12.11절).
    plume_compiler_detail::MovePlumeLiveValueMessagesLast(request, result);

    // 어느 단계든 Error가 있으면 거짓이다(모으기의 InternalError·결합 TypeMismatch 포함).
    result.succeeded = SystemCompileNoErrors(result);

    // 형식 구역 PortBindings의 글 사본(09.8.8절 — 성공한 결과만 형식으로 쓴다). 근원 테이블도
    // 성공한 결과에만 남긴다(9.9.4절 — 두 구역은 함께 있다).
    if (!result.succeeded) {
        result.portSources.Clear();
    } else if (auto copied = detail::PlumeCopyPortBindings(request, names, result); !copied) {
        return Out::Failure(copied.Error());
    }

    return Out::Success(Move(result));
}

} // namespace rocks
