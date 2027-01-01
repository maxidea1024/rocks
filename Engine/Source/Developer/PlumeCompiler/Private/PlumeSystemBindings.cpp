#include "PlumeSystemBindings.h"

#include "PlumeCompilerAllocator.h"
#include "PlumeSystemCollections.h"

#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Plume/PlumeControlColumns.h>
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
constexpr StringView BindSystemPrefix = "System.";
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
// callPath는 빔)이고, 같은 자리의 같은 메시지(code·subject·detail·suggestion)는 한 번이다.
// ParameterNotProvided는 원인이 선언 하나라 subject당 하나(처음 읽은 스크립트 자리)다. false는 할당
// 실패뿐이다.
bool BindAddMessage(PlumeCompiledSystem& result, PlumeCompileMessageCode code, StringView subject,
                    const BindScript& at, StringView messageDetail = StringView(),
                    StringView suggestion = StringView()) noexcept {
    const bool perSubject = code == PlumeCompileMessageCode::ParameterNotProvided;
    for (usize index = at.firstMessage; index < result.messages.Size(); ++index) {
        const PlumeCompileMessage& earlier = result.messages[index];
        if (earlier.code == code && earlier.subject.View() == subject &&
            earlier.detail.View() == messageDetail && earlier.suggestion.View() == suggestion &&
            (perSubject || (earlier.role == at.role && earlier.emitter == at.emitterId))) {
            return true;
        }
    }

    PlumeCompileMessage message(detail::PlumeCompilerAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    message.role = at.role;
    message.emitter = at.emitterId;
    return message.subject.TryAppend(subject) && message.detail.TryAppend(messageDetail) &&
           message.suggestion.TryAppend(suggestion) && result.messages.TryPushBack(Move(message));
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

// 시스템 단계가 읽는 자기 인스턴스 속성이면 참이다(06.12.11 uniform 근원 4a — System.이나 첫
// 마디가 켠 이미터 이름인 이름). 번역기가 인스턴스 이름을 가르는 규칙(IsInstanceName)과 같이
// 대소문자를 구별한다. 별칭 없는 Emitter.는 시스템 틀에서 아무도 쓸 수 없는 이름이라 아니다.
bool BindIsOwnInstanceAttribute(PlumeScriptRole role,
                                Span<const PlumeSystemCompileEmitter> emitters,
                                StringView text) noexcept {
    if (role != PlumeScriptRole::SystemSpawn && role != PlumeScriptRole::SystemUpdate &&
        role != PlumeScriptRole::EmitterSpawn && role != PlumeScriptRole::EmitterUpdate) {
        return false;
    }

    if (text.StartsWith(BindSystemPrefix, StringComparison::CaseSensitive)) {
        return true;
    }

    for (const PlumeSystemCompileEmitter& emitter : emitters) {
        const usize length = emitter.name.ByteCount();
        if (emitter.enabled && length > 0 && text.ByteCount() > length + 1 &&
            text.StartsWith(emitter.name, StringComparison::CaseSensitive) &&
            text.Data()[length] == '.') {
            return true;
        }
    }

    return false;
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

// 즉시 상수 하나의 요청 값 고르기다. matched는 이름·타입이 같고 길이도 맞는 요청 값(없으면 null —
// 기본값을 쓴다)이고, reported면 problem 메시지(길이가 다르면 InvalidPinValue, 이름만 같으면
// LiveConstantTypeMismatch)를 낸다.
struct BindLiveValue {
    const PlumeCompileConstant* matched = nullptr;
    PlumeCompileMessageCode problem = PlumeCompileMessageCode::InternalError;
    bool reported = false;
};

BindLiveValue BindChooseLiveValue(const PlumeSystemCompileRequest& request, StringView name,
                                  PlumeTypeId type, usize defaultBytes) noexcept {
    // UE OverrideModuleConstants.Find처럼 이름과 타입이 함께 같은 값을 찾는다.
    BindLiveValue chosen;
    bool otherType = false;
    for (const PlumeCompileConstant& value : request.rapidIterationValues) {
        if (!NameTextEquals(value.name, name)) {
            continue;
        }

        if (value.type == type) {
            chosen.matched = &value;
            break;
        }

        otherType = true;
    }

    if (chosen.matched != nullptr && chosen.matched->value.Size() != defaultBytes) {
        chosen.problem = PlumeCompileMessageCode::InvalidPinValue;
        chosen.reported = true;
        chosen.matched = nullptr;
    } else if (chosen.matched == nullptr && otherType) {
        chosen.problem = PlumeCompileMessageCode::LiveConstantTypeMismatch;
        chosen.reported = true;
    }

    return chosen;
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

    const BindLiveValue chosen =
        BindChooseLiveValue(request, name, uniform.type, uniform.defaultValue.Size());
    if (chosen.reported && !BindAddMessage(result, chosen.problem, name, at)) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    const Span<const uint8> value =
        chosen.matched != nullptr ? chosen.matched->value : uniform.defaultValue.View();
    if (!BindCopyBytes(value, constant.value) ||
        !result.liveConstants.TryPushBack(Move(constant))) {
        return Result<int32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<int32>::Success(static_cast<int32>(result.liveConstants.Size() - 1));
}

// User 매개변수 근원이다(규칙 3). 이름이 없으면 -1, 타입이 다르면 TypeMismatch를 더하고 -2다.
Result<int32> BindUser(const PlumeSystemCompileRequest& request, StringView name, PlumeTypeId type,
                       const BindScript& at, PlumeCompiledSystem& result) noexcept {
    auto found = request.registry.Names().TryFind(name);
    if (!found) {
        return Result<int32>::Success(BindUserMissing);
    }

    for (usize index = 0; index < request.userParameters.Size(); ++index) {
        const PlumeUserParameterDecl& decl = request.userParameters[index];
        if (decl.name != found.Value()) {
            continue;
        }

        if (decl.type == type) {
            return Result<int32>::Success(static_cast<int32>(index));
        }

        if (!BindAddMessage(result, PlumeCompileMessageCode::TypeMismatch, name, at)) {
            return Result<int32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<int32>::Success(BindUserMismatch);
    }

    return Result<int32>::Success(BindUserMissing);
}

// 컬렉션 매개변수 근원이다(규칙 3a — Docs/Design/Plume/12-GameplayIntegration/
// 12.11-Pu11a1CollectionCompile.ko.md 12.11.5절). 찾으면 컬렉션 매개변수 표 번호, 찾지 못하거나
// 타입이 다르면 메시지(ParameterCollectionNotFound·ParameterCollectionParameterMissing — Error)를
// 더하고 -1이다.
Result<int32> BindCollection(const PlumeSystemCompileRequest& request, StringView name,
                             PlumeTypeId type, const BindScript& at,
                             PlumeCompiledSystem& result) noexcept {
    using Out = Result<int32>;
    NamePool& names = request.registry.Names();
    auto found = detail::LookupPlumeCollection(request.collections, names, name);
    if (!found) {
        return Out::Failure(found.Error());
    }

    const detail::PlumeCollectionLookup& lookup = found.Value();
    if (lookup.status == detail::PlumeCollectionLookupStatus::Found &&
        lookup.parameter->type == type) {
        return detail::AddPlumeCollectionParameter(names, lookup, result);
    }

    bool added = false;
    if (lookup.status == detail::PlumeCollectionLookupStatus::Found ||
        lookup.status == detail::PlumeCollectionLookupStatus::ParameterMissing) {
        auto collection = names.Acquire(lookup.collection.collectionNamespace);
        if (!collection) {
            return Out::Failure(collection.Error());
        }

        added = BindAddMessage(result, PlumeCompileMessageCode::ParameterCollectionParameterMissing,
                               name, at, collection.Value().View(), PlumeTypeRegistry::Name(type));
    } else {
        added = BindAddMessage(result, PlumeCompileMessageCode::ParameterCollectionNotFound, name,
                               at, detail::PlumeCollectionProblemDetail(lookup.status));
    }

    return added ? Out::Success(-1) : Out::Failure(ErrorCode::OutOfMemory);
}

// 외부 값 하나(uniform 또는 시스템 단계 인스턴스 매개변수 — 8.15.3절)의 근원이다(규칙 1–3·5 —
// 즉시 상수는 BindUniform이 먼저 가른다). 근원이 없으면 Unbound이고, 오류 메시지를 이미 낸 것이
// 아니면 ParameterNotProvided Warning을 더한다.
Result<PlumeUniformSource> BindExternal(const PlumeSystemCompileRequest& request, StringView text,
                                        PlumeTypeId type, const BindScript& at,
                                        PlumeCompiledSystem& result) noexcept {
    using Out = Result<PlumeUniformSource>;
    const int32 context = at.emitter;

    // 1. 입자 단계면 인스턴스 열.
    if (context != BindNoEmitter) {
        if (auto variable = result.instanceLayout.FindVariable(text); variable) {
            if (result.instanceLayout.Variable(variable.Value()).type != type) {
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
        auto user = BindUser(request, text, type, at, result);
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

    // 3a. 매개변수 컬렉션(메시지는 모두 Error라 ParameterNotProvided를 더하지 않는다).
    if (detail::IsPlumeCollectionName(text)) {
        auto collection = BindCollection(request, text, type, at, result);
        if (!collection) {
            return Out::Failure(collection.Error());
        }

        if (collection.Value() < 0) {
            return Out::Success(PlumeUniformSource{});
        }

        return Out::Success(
            PlumeUniformSource{PlumeUniformSourceKind::Collection, collection.Value(), context});
    }

    // 4a. 아무 스크립트도 쓰지 않는 자기 인스턴스 속성은 처음 값 0이다(UE도 데이터셋 속성으로 읽어
    // 0 — PUD553). 근원 없는 값이 아니라 메시지가 없다.
    if (BindIsOwnInstanceAttribute(at.role, request.emitters, text)) {
        return Out::Success(PlumeUniformSource{});
    }

    // 5. 근원 없음(UE는 매개변수 저장소 0으로 조용히 돈다 — PUD83).
    if (!BindAddMessage(result, PlumeCompileMessageCode::ParameterNotProvided, text, at)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(PlumeUniformSource{});
}

// uniform 하나의 근원이다. 즉시 상수 마커(기본값 byte)가 있으면 즉시 상수(규칙 4 — 외부 상수는
// 기본값이 없다), 아니면 BindExternal이다.
Result<PlumeUniformSource> BindUniform(const PlumeSystemCompileRequest& request,
                                       const PlumeCompiledUniform& uniform, const BindScript& at,
                                       PlumeCompiledSystem& result) noexcept {
    using Out = Result<PlumeUniformSource>;
    if (uniform.defaultValue.IsEmpty()) {
        return BindExternal(request, uniform.name.View(), uniform.type, at, result);
    }

    auto index = BindLiveConstant(request, uniform, at, result);
    if (!index) {
        return Out::Failure(index.Error());
    }

    return Out::Success(index.Value() < 0 ? PlumeUniformSource{}
                                          : PlumeUniformSource{PlumeUniformSourceKind::LiveConstant,
                                                               index.Value(), at.emitter});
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
    const Result<PlumeTypeId> spawnInfoType = PlumeTypeRegistry::Find(PlumeSpawnInfoTypeName);
    // 엔진 타입이라 찾기 실패는 등록 실패(OutOfMemory 등)뿐이다 — 결합을 비우지 않고 알린다.
    if (!stateType) {
        return Result<void>::Failure(stateType.Error());
    }

    if (!spawnInfoType) {
        return Result<void>::Failure(spawnInfoType.Error());
    }

    // 열 규칙은 결과 읽기와 같은 PlumeControlColumns다(읽기가 다시 만들어 비교한다).
    result.systemExecutionState = PlumeFindSystemStateColumn(layout, stateType.Value());
    if (result.systemExecutionState == PlumeNoControlColumn &&
        !BindAddMessage(result, PlumeCompileMessageCode::SystemStateNotWritten,
                        PlumeSystemExecutionStateName, at)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < request.emitters.Size(); ++index) {
        const PlumeSystemCompileEmitter& emitter = request.emitters[index];
        if (!emitter.enabled) {
            continue;
        }

        PlumeCompiledEmitter& slot = result.emitters[index];
        slot.executionState = PlumeFindEmitterStateColumn(layout, emitter.name, stateType.Value());
        at.emitterId = emitter.id;
        if (slot.executionState == PlumeNoControlColumn &&
            !BindAddMessage(result, PlumeCompileMessageCode::EmitterStateNotWritten, emitter.name,
                            at)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto spawnInfos = PlumeCollectSpawnInfoColumns(layout, emitter.name,
                                                           spawnInfoType.Value(), slot.spawnInfos);
            !spawnInfos) {
            return spawnInfos;
        }
    }

    return Result<void>::Success();
}

// 한 스크립트의 uniform·인스턴스 매개변수 근원을 정한다. link 자리 uniform(linkSlots — 08.18.3절)은
// 근원이 없고(Unbound) 메시지도 내지 않는다(link가 행 값으로 바꾼다).
Result<void> BindScriptSources(const PlumeSystemCompileRequest& request, const BindScript& entry,
                               PlumeCompiledSystem& result) noexcept {
    PlumeCompiledScript& script = *entry.script;
    script.uniformSources.Clear();
    for (usize index = 0; index < script.uniforms.Size(); ++index) {
        bool linkSlot = false;
        for (const PlumeLinkSlotEntry& slot : script.linkSlots) {
            linkSlot = linkSlot || slot.uniform == index;
        }

        if (linkSlot) {
            if (!script.uniformSources.TryPushBack(PlumeUniformSource{})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        auto source = BindUniform(request, script.uniforms[index], entry, result);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        if (!script.uniformSources.TryPushBack(source.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 시스템 단계 인스턴스 매개변수도 같은 규칙이다(근원 Engine·User·Unbound — 8.15.3절). 컬렉션
    // 값은 시스템 단계에서도 uniform이라(UE NiagaraHlslTranslator.cpp:6739) 인스턴스 매개변수
    // 이름이 NPC.면 번역 모순이다(12.11.5절).
    script.parameterSources.Clear();
    for (const PlumeCompiledParameter& parameter : script.parameters) {
        if (detail::IsPlumeCollectionName(parameter.name.View())) {
            if (!BindAddMessage(result, PlumeCompileMessageCode::InternalError,
                                parameter.name.View(), entry) ||
                !script.parameterSources.TryPushBack(PlumeUniformSource{})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        auto source = BindExternal(request, parameter.name.View(), parameter.type, entry, result);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        if (!script.parameterSources.TryPushBack(source.Value())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> BindPlumeLinkInput(const PlumeSystemCompileRequest& request,
                                PlumeCompiledScript& script, int32 emitter, Guid emitterId,
                                PlumeCompiledSystem& result) noexcept {
    const usize firstMessage = result.messages.Size();
    const BindScript entry{&script, emitter, PlumeScriptRole::ParticleUpdate, emitterId,
                           firstMessage};
    if (auto bound = BindScriptSources(request, entry, result); !bound) {
        return bound;
    }

    // 같은 그래프의 None 갱신 결합이 이미 같은 메시지를 냈다(8.18.3절 4).
    if (result.messages.Size() > firstMessage) {
        if (auto removed =
                result.messages.TryRemoveAt(firstMessage, result.messages.Size() - firstMessage);
            !removed) {
            return removed;
        }
    }

    return Result<void>::Success();
}

void MovePlumeLiveValueMessagesLast(const PlumeSystemCompileRequest& request,
                                    PlumeCompiledSystem& result) noexcept {
    // 즉시 상수 차례로 그 값 메시지를 끝으로 옮긴다. 결합이 낸 것은 같은 code·subject의 마지막
    // 메시지다(결합은 스크립트 컴파일 뒤다). 끝으로 옮긴 것은 다시 찾지 않도록 앞부분만 본다.
    usize kept = result.messages.Size();
    for (const PlumeLiveConstant& constant : result.liveConstants) {
        const BindLiveValue chosen = BindChooseLiveValue(
            request, constant.name.View(), constant.type, constant.defaultValue.Size());
        if (!chosen.reported) {
            continue;
        }

        for (usize index = kept; index > 0; --index) {
            PlumeCompileMessage& message = result.messages[index - 1];
            if (message.code != chosen.problem || message.subject.View() != constant.name.View()) {
                continue;
            }

            // 뒤 메시지를 한 칸씩 당기고 이 메시지를 맨 끝에 둔다(나머지 차례 유지).
            PlumeCompileMessage moved = Move(message);
            for (usize at = index - 1; at + 1 < result.messages.Size(); ++at) {
                result.messages[at] = Move(result.messages[at + 1]);
            }

            result.messages[result.messages.Size() - 1] = Move(moved);

            --kept;
            break;
        }
    }
}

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

        // 처리기 스크립트도 자기 uniform 근원을 가진다(08.21.3절 — 처리기 차례).
        for (PlumeCompiledScript& handler : slot.eventHandlerScripts) {
            if (!scripts.TryPushBack(BindScript{&handler, emitter, PlumeScriptRole::ParticleEvent,
                                                slot.id, firstMessage})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 시뮬레이션 단계 스크립트도 같다(08.32.6절 — 켜진 단계 차례).
        for (PlumeCompiledScript& simStage : slot.simStageScripts) {
            if (!scripts.TryPushBack(BindScript{&simStage, emitter,
                                                PlumeScriptRole::ParticleSimulationStage, slot.id,
                                                firstMessage})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    for (const BindScript& entry : scripts) {
        if (auto bound = BindScriptSources(request, entry, result); !bound) {
            return bound;
        }
    }

    return BindControls(request, result);
}

} // namespace rocks::plume_compiler_detail
