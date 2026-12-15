#include "PlumeSystemBindings.h"

#include "PlumeCompilerAllocator.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView BindEnginePrefix = "Engine.";
constexpr StringView BindEngineEmitterPrefix = "Engine.Emitter.";
constexpr StringView BindEmitterPrefix = "Emitter.";
constexpr StringView BindUserPrefix = "User.";
constexpr StringView BindSystemStateName = "System.ExecutionState";
constexpr StringView BindExecutionStateSuffix = ".ExecutionState";
constexpr StringView BindNameSeparator = ".";
// 생성 정보 타입 이름이다(8.5절 — PU5가 등록한다. 그 전에는 찾지 못해 spawnInfos가 빈다).
constexpr StringView BindSpawnInfoTypeName = "PlumeSpawnInfo";
constexpr int32 BindNoEmitter = -1;
// BindUser 결과다(0 이상은 userParameters 번호).
constexpr int32 BindUserMissing = -1;
constexpr int32 BindUserMismatch = -2;

// 결합할 스크립트 하나와 그 이미터 문맥이다(시스템 단계면 -1). role·emitterId·firstMessage는
// 결합 메시지 자리다(06.12.11 PU4e5).
struct BindScript {
    PlumeCompiledScript* script = nullptr;
    int32 emitter = BindNoEmitter;
    PlumeScriptRole role = PlumeScriptRole::SystemSpawn;
    Guid emitterId;
    // 결합이 처음 낸 메시지 번호다(그 뒤에서 같은 code·subject를 찾는다).
    usize firstMessage = 0;
};

// 결합 메시지다. 자리는 그 메시지를 낸 스크립트(role·이미터 — uniform 읽기는 스크립트 단위라
// callPath는 빔)이고, 같은 자리의 같은 메시지는 한 번이다. ParameterNotProvided는 원인이 선언
// 하나라 subject당 하나(처음 읽은 스크립트 자리)다. false는 할당 실패뿐이다.
bool BindAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code, StringView subject,
                    const BindScript& at) noexcept {
    const bool perSubject = code == PlumeCompileMessageCode::ParameterNotProvided;
    for (usize index = at.firstMessage; index < result.messages.Size(); ++index) {
        const PlumeCompileMessage& earlier = result.messages[index];
        if (earlier.code == code && earlier.subject.View() == subject &&
            (perSubject || (earlier.role == at.role && earlier.emitter == at.emitterId))) {
            return true;
        }
    }

    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = at.role;
    message.emitter = at.emitterId;
    return message.subject.TryAppend(subject) && result.messages.TryPushBack(Move(message));
}

// 이미터 이름의 slot 번호다(대소문자 무시 — 이미터 이름 규칙). 없으면 -1이다.
int32 BindFindEmitter(Span<const PlumeSystemCompileEmitter> emitters, StringView name) noexcept {
    for (usize index = 0; index < emitters.Size(); ++index) {
        if (EqualsIgnoringAsciiCase(emitters[index].name, name)) {
            return static_cast<int32>(index);
        }
    }

    return BindNoEmitter;
}

// 엔진 상수 표 번호다.
int32 BindEngineIndex(const PlumeEngineConstant* constant) noexcept {
    return static_cast<int32>(constant - PlumeEngineConstants().Data());
}

// 엔진 값 근원이다(규칙 2). 표 이름이면 그 값(이미터 값인데 이미터 문맥이 없으면 근원 없음),
// Engine.<f>.X면 이미터 f의 Engine.Emitter.X, <f>.X면 이미터 f의 Emitter.X다. 찾으면 참이다.
Result<bool> BindEngine(StringView text, int32 context,
                        Span<const PlumeSystemCompileEmitter> emitters,
                        PlumeUniformSource& source) noexcept {
    if (const PlumeEngineConstant* constant = FindPlumeEngineConstant(text)) {
        const bool emitterValue = constant->name.StartsWith(BindEngineEmitterPrefix) ||
                                  constant->name.StartsWith(BindEmitterPrefix);
        if (emitterValue && context == BindNoEmitter) {
            return Result<bool>::Success(false);
        }

        source =
            PlumeUniformSource{PlumeUniformSourceKind::Engine, BindEngineIndex(constant), context};
        return Result<bool>::Success(true);
    }

    const bool engine = text.StartsWith(BindEnginePrefix);
    const usize skip = engine ? BindEnginePrefix.ByteCount() : 0;
    const StringView rest = text.SliceBytes(skip, text.ByteCount() - skip);
    usize dot = 0;
    while (dot < rest.ByteCount() && rest.Data()[dot] != '.') {
        ++dot;
    }

    if (dot == 0 || dot >= rest.ByteCount()) {
        return Result<bool>::Success(false);
    }

    const int32 emitter = BindFindEmitter(emitters, rest.SliceBytes(0, dot));
    if (emitter == BindNoEmitter) {
        return Result<bool>::Success(false);
    }

    StringBuilder<> table(detail::PlumeCompilerAllocator());
    if (!table.TryAppend(engine ? BindEngineEmitterPrefix : BindEmitterPrefix) ||
        !table.TryAppend(rest.SliceBytes(dot + 1, rest.ByteCount() - dot - 1))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    const PlumeEngineConstant* constant = FindPlumeEngineConstant(table.View());
    if (constant == nullptr) {
        return Result<bool>::Success(false);
    }

    source = PlumeUniformSource{PlumeUniformSourceKind::Engine, BindEngineIndex(constant), emitter};
    return Result<bool>::Success(true);
}

bool BindCopyBytes(Span<const uint8> from, Array<uint8>& to) noexcept {
    to.Clear();
    return static_cast<bool>(to.TryAppend(from));
}

// 즉시 상수 번호다(규칙 4 — 처음 보면 더한다). 같은 이름 다른 타입이면 TypeMismatch를 더하고
// -1이다. 값은 같은 이름·타입 요청 값, 없으면 기본값이다(이름만 같으면 LiveConstantTypeMismatch,
// 길이가 다르면 InvalidPinValue).
Result<int32> BindLiveConstant(const PlumeSystemCompileRequest& request,
                               const PlumeCompiledUniform& uniform, const BindScript& at,
                               PlumeCompiledSystem& result) noexcept {
    const StringView name = uniform.name.View();
    for (usize index = 0; index < result.liveConstants.Size(); ++index) {
        if (!NameTextEquals(result.liveConstants[index].name.View(), name)) {
            continue;
        }

        if (result.liveConstants[index].type == uniform.type) {
            return Result<int32>::Success(static_cast<int32>(index));
        }

        if (!BindAddMessage(result, PlumeCompileMessageCode::TypeMismatch, name, at)) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<int32>::Success(-1);
    }

    PlumeLiveConstant constant(detail::PlumeCompilerAllocator());
    constant.type = uniform.type;
    if (!constant.name.TryAppend(name) ||
        !BindCopyBytes(uniform.defaultValue.View(), constant.defaultValue)) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    // UE OverrideModuleConstants.Find처럼 이름과 타입이 함께 같은 값을 찾는다.
    const PlumeCompileConstant* matched = nullptr;
    bool otherType = false;
    for (const PlumeCompileConstant& value : request.rapidIterationValues) {
        if (!NameTextEquals(value.name, name)) {
            continue;
        }

        if (value.type == uniform.type) {
            matched = &value;
            break;
        }

        otherType = true;
    }

    PlumeCompileMessageCode problem = PlumeCompileMessageCode::InternalError;
    bool reported = false;
    if (matched != nullptr && matched->value.Size() != uniform.defaultValue.Size()) {
        problem = PlumeCompileMessageCode::InvalidPinValue;
        reported = true;
        matched = nullptr;
    } else if (matched == nullptr && otherType) {
        problem = PlumeCompileMessageCode::LiveConstantTypeMismatch;
        reported = true;
    }

    if (reported && !BindAddMessage(result, problem, name, at)) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    const Span<const uint8> value =
        matched != nullptr ? matched->value : uniform.defaultValue.View();
    if (!BindCopyBytes(value, constant.value) ||
        !result.liveConstants.TryPushBack(Move(constant))) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<int32>::Success(static_cast<int32>(result.liveConstants.Size() - 1));
}

// User 매개변수 근원이다(규칙 3). 이름이 없으면 -1, 타입이 다르면 TypeMismatch를 더하고 -2다.
Result<int32> BindUser(const PlumeSystemCompileRequest& request,
                       const PlumeCompiledUniform& uniform, const BindScript& at,
                       PlumeCompiledSystem& result) noexcept {
    auto found = request.registry.Names().TryFind(uniform.name.View());
    if (!found) {
        return Result<int32>::Success(BindUserMissing);
    }

    for (usize index = 0; index < request.userParameters.Size(); ++index) {
        const PlumeUserParameterDecl& decl = request.userParameters[index];
        if (decl.name != found.Value()) {
            continue;
        }

        if (decl.type == uniform.type) {
            return Result<int32>::Success(static_cast<int32>(index));
        }

        if (!BindAddMessage(result, PlumeCompileMessageCode::TypeMismatch, uniform.name.View(),
                            at)) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<int32>::Success(BindUserMismatch);
    }

    return Result<int32>::Success(BindUserMissing);
}

// uniform 하나의 근원이다. 근원이 없으면 Unbound이고, 오류 메시지를 이미 낸 것이 아니면
// ParameterNotProvided Warning을 더한다.
Result<PlumeUniformSource> BindUniform(const PlumeSystemCompileRequest& request,
                                       const PlumeCompiledUniform& uniform, const BindScript& at,
                                       PlumeCompiledSystem& result) noexcept {
    using Out = Result<PlumeUniformSource>;
    const int32 context = at.emitter;
    const StringView text = uniform.name.View();
    // 즉시 상수 표지(기본값 byte)가 있으면 즉시 상수다(외부 상수는 기본값이 없다).
    if (!uniform.defaultValue.IsEmpty()) {
        auto index = BindLiveConstant(request, uniform, at, result);
        if (!index) {
            return Out::Failure(index.Error());
        }

        return Out::Success(
            index.Value() < 0
                ? PlumeUniformSource{}
                : PlumeUniformSource{PlumeUniformSourceKind::LiveConstant, index.Value(), context});
    }

    // 1. 입자 단계면 인스턴스 열.
    if (context != BindNoEmitter) {
        if (auto variable = result.instanceLayout.FindVariable(text); variable) {
            if (result.instanceLayout.Variable(variable.Value()).type != uniform.type) {
                if (!BindAddMessage(result, PlumeCompileMessageCode::TypeMismatch, text, at)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }

                return Out::Success(PlumeUniformSource{});
            }

            return Out::Success(PlumeUniformSource{PlumeUniformSourceKind::InstanceAttribute,
                                                   variable.Value(), context});
        }
    }

    // 2. 엔진 값.
    PlumeUniformSource source;
    auto engine = BindEngine(text, context, request.emitters, source);
    if (!engine) {
        return Out::Failure(engine.Error());
    }

    if (engine.Value()) {
        return Out::Success(source);
    }

    // 3. User 매개변수.
    if (text.StartsWith(BindUserPrefix)) {
        auto user = BindUser(request, uniform, at, result);
        if (!user) {
            return Out::Failure(user.Error());
        }

        if (user.Value() >= 0) {
            return Out::Success(
                PlumeUniformSource{PlumeUniformSourceKind::User, user.Value(), context});
        }

        if (user.Value() == BindUserMismatch) {
            return Out::Success(PlumeUniformSource{});
        }
    }

    // 5. 근원 없음(UE는 매개변수 저장소 0으로 조용히 돈다 — PUD83).
    if (!BindAddMessage(result, PlumeCompileMessageCode::ParameterNotProvided, text, at)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(PlumeUniformSource{});
}

// 인스턴스 layout에서 이름·타입이 맞는 변수 번호다. 없거나 타입이 다르면 -1이다.
int32 BindStateColumn(const PlumeDataSetLayout& layout, StringView name,
                      const Result<PlumeTypeId>& type) noexcept {
    auto variable = layout.FindVariable(name);
    if (!variable || !type || layout.Variable(variable.Value()).type != type.Value()) {
        return -1;
    }

    return variable.Value();
}

// 이미터 제어 결합이다(UE SystemExecutionStateAccessor·EmitterExecutionStateAccessors·
// EmitterSpawnInfoAccessors).
// 메시지 자리는 role SystemSpawn(시스템 스크립트가 쓰는 열)이고, 이미터 상태는 그 이미터다.
Result<void> BindControls(const PlumeSystemCompileRequest& request,
                          PlumeCompiledSystem& result) noexcept {
    const PlumeDataSetLayout& layout = result.instanceLayout;
    BindScript at;
    at.firstMessage = result.messages.Size();
    const Result<PlumeTypeId> stateType = PlumeTypeRegistry::Find(PlumeExecutionStateTypeName);
    const Result<PlumeTypeId> spawnInfoType = PlumeTypeRegistry::Find(BindSpawnInfoTypeName);
    result.systemExecutionState = BindStateColumn(layout, BindSystemStateName, stateType);
    if (result.systemExecutionState < 0 &&
        !BindAddMessage(result, PlumeCompileMessageCode::SystemStateNotWritten, BindSystemStateName,
                        at)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        if (!emitter.enabled) {
            continue;
        }

        PlumeCompiledEmitter& slot = result.emitters[index];
        StringBuilder<> state(detail::PlumeCompilerAllocator());
        if (!state.TryAppend(emitter.name) || !state.TryAppend(BindExecutionStateSuffix)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        slot.executionState = BindStateColumn(layout, state.View(), stateType);
        at.emitterId = emitter.id;
        if (slot.executionState < 0 &&
            !BindAddMessage(result, PlumeCompileMessageCode::EmitterStateNotWritten, emitter.name,
                            at)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!spawnInfoType) {
            continue;
        }

        StringBuilder<> prefix(detail::PlumeCompilerAllocator());
        if (!prefix.TryAppend(emitter.name) || !prefix.TryAppend(BindNameSeparator)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (int32 variable = 0; variable < layout.VariableCount(); ++variable) {
            const PlumeDataSetVariable entry = layout.Variable(variable);
            if (entry.type == spawnInfoType.Value() && entry.name.StartsWith(prefix.View()) &&
                !slot.spawnInfos.TryPushBack(variable)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BindPlumeSystem(const PlumeSystemCompileRequest& request,
                             PlumeCompiledSystem& result) noexcept {
    const usize firstMessage = result.messages.Size();
    Array<BindScript> scripts(detail::PlumeCompilerAllocator());
    if (!scripts.TryPushBack(BindScript{&result.systemSpawn, BindNoEmitter,
                                        PlumeScriptRole::SystemSpawn, Guid(), firstMessage}) ||
        !scripts.TryPushBack(BindScript{&result.systemUpdate, BindNoEmitter,
                                        PlumeScriptRole::SystemUpdate, Guid(), firstMessage})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < result.emitters.Size(); ++index) {
        PlumeCompiledEmitter& slot = result.emitters[index];
        if (!slot.enabled) {
            continue;
        }

        const int32 emitter = static_cast<int32>(index);
        if (!scripts.TryPushBack(BindScript{&slot.particleSpawn, emitter,
                                            PlumeScriptRole::ParticleSpawn, slot.id,
                                            firstMessage}) ||
            !scripts.TryPushBack(BindScript{&slot.particleUpdate, emitter,
                                            PlumeScriptRole::ParticleUpdate, slot.id,
                                            firstMessage})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const BindScript& entry : scripts) {
        PlumeCompiledScript& script = *entry.script;
        script.uniformSources.Clear();
        for (const PlumeCompiledUniform& uniform : script.uniforms) {
            auto source = BindUniform(request, uniform, entry, result);
            if (!source) {
                return Result<void>::Failure(source.Error());
            }

            if (!script.uniformSources.TryPushBack(source.Value())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return BindControls(request, result);
}

} // namespace rocks::plume_compiler_detail
