#include "ScriptSessionCVars.h"

#include <Base/NumericLimits.h>
#include <Config/CVarHandle.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigSnapshot.h>
#include <Core/Error.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptWorldLog.h"

// script session의 내장 CVar 지원 구현이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D2–D7,
// 25.6절 d3-D4·D5, 25.12절 d5-D2–D5).
namespace rocks::detail {

namespace {

constexpr StringView CVarLiteralKind = "CVarRef";
constexpr StringView CVarValueName = "CVarRef.Value";
constexpr StringView CVarFindName = "CVars.Find";
// `CVars.Find<T>(s): CVarRef<T>?`의 서술자다(인자 string Buf 1, 결과 `?<x>` Ref 1 — null은 없음).
constexpr StringView CVarFindDescriptor = "s>?<x>";
constexpr StringView NoSettingsReason = "the World has no settings context";
constexpr StringView SettingsGetName = "Settings.Get";
// `Settings.Get<T>(): T`의 서술자다(인자 없음, 결과 struct Buf 1 — d5-D3).
constexpr StringView SettingsGetDescriptor = ">st";
constexpr StringView CVarChangedName = "CVars.Changed";
// `on CVars.Changed()`의 서술자다(발행자 `x` — 구독 instance 자신, 인자 없음 — d3-D2).
constexpr StringView CVarChangedDescriptor = "x>void";
// 언어 이벤트 묶음 값이다(이벤트가 하나라 고정 — 0은 쓰지 않는다).
constexpr uint64 CVarChangedValue = 1;
// `@cvar` 기본값 표기 버퍼 크기다(수·bool — 문자열은 원문을 그대로 넘긴다).
constexpr usize DefaultTextBytes = 64;
// 한쪽만 쓴 int 범위의 다른 끝이다(Config 범위는 int64 표현 범위 안의 정수 double — -2^63과 2^63
// 아래 가장 큰 double).
constexpr double Int64RangeBottom = -9223372036854775808.0;
constexpr double Int64RangeTop = 9223372036854774784.0;

// Sparks가 읽는 CVar 값 타입이다(d-D4). 언어 함수 묶음 값으로도 쓴다(0은 없음).
enum class CVarScriptType : uint8 {
    None,
    Bool,
    Int,
    Float,
    String
};

struct CVarScriptTypeEntry {
    StringView name;
    // `CVarRef<T>.Value`의 서술자다(수신자 `x` Ref 1, 결과 T).
    StringView valueDescriptor;
    CVarScriptType type;
};

constexpr CVarScriptTypeEntry CVarScriptTypes[] = {
    {"bool", "x>b", CVarScriptType::Bool},
    {"int", "x>i64", CVarScriptType::Int},
    {"float", "x>f64", CVarScriptType::Float},
    {"string", "x>s", CVarScriptType::String},
};

StringView ScriptTypeName(CVarScriptType type) noexcept {
    for (const CVarScriptTypeEntry& entry : CVarScriptTypes) {
        if (entry.type == type) {
            return entry.name;
        }
    }

    return "none";
}

CVarScriptType ScriptTypeNamed(StringView name) noexcept {
    for (const CVarScriptTypeEntry& entry : CVarScriptTypes) {
        if (entry.name == name) {
            return entry.type;
        }
    }

    return CVarScriptType::None;
}

// 변수 칸 종류가 Sparks에서 읽히는 타입이다(d-D4 — Name·Opaque는 없음).
CVarScriptType ScriptTypeOfKind(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
        return CVarScriptType::Bool;
    case ValueKind::Int32:
    case ValueKind::Int64:
    case ValueKind::Enum:
        return CVarScriptType::Int;
    case ValueKind::Float32:
    case ValueKind::Float64:
        return CVarScriptType::Float;
    case ValueKind::Utf8String:
        return CVarScriptType::String;
    default:
        return CVarScriptType::None;
    }
}

// 링크 거부 사유에 쓰는 칸 종류 이름이다.
StringView KindName(ValueKind kind) noexcept {
    switch (kind) {
    case ValueKind::Bool:
        return "bool";
    case ValueKind::Int32:
        return "int32";
    case ValueKind::Int64:
        return "int64";
    case ValueKind::Enum:
        return "an enum";
    case ValueKind::Float32:
        return "float32";
    case ValueKind::Float64:
        return "float64";
    case ValueKind::Utf8String:
        return "a string";
    case ValueKind::Name:
        return "a name";
    default:
        return "an unsupported kind";
    }
}

// `<` 앞 머리다(`CVars.Find<int>` → `CVars.Find` — host가 같은 규칙으로 고른다).
StringView HeadOf(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == '<') {
            return StringView(name.Data(), at);
        }
    }

    return name;
}

// 이름의 첫 `<`와 마지막 `>` 사이다(`CVarRef<float>` → `float`, 없으면 빈 글자).
StringView TypeArgumentOf(StringView name) noexcept {
    usize open = name.ByteCount();
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == '<') {
            open = at;
            break;
        }
    }

    if (open == name.ByteCount() || name.ByteCount() < open + 2 ||
        name.Data()[name.ByteCount() - 1] != '>') {
        return StringView();
    }

    return StringView(name.Data() + open + 1, name.ByteCount() - open - 2);
}

ScriptSession& SessionOf(void* context) noexcept {
    return static_cast<ScriptCVarSupport*>(context)->Session();
}

World* SettingsWorldOf(void* context) noexcept {
    return SessionOf(context).SettingsWorld();
}

// 링크·등록이 읽는 설정 문맥이다(World가 없는 임시 Registry 묶음은 그 context의 설정 —
// Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D1).
config::ConfigContext* SettingsOf(void* context) noexcept {
    return SessionOf(context).LinkSettings();
}

// 링크 때 칸 종류다(문맥의 최신 snapshot — Register가 새 칸을 바로 게시한다).
ValueKind LinkKind(const config::ConfigContext& settings, cvar::Index index) noexcept {
    const auto snapshot = settings.Acquire();
    return snapshot ? cvar::DynamicKind(*snapshot, index) : ValueKind::Opaque;
}

cvar::Index IndexOfValue(uint64 value) noexcept {
    return value < cvar::Index::None ? cvar::Index{static_cast<uint32>(value)} : cvar::Index{};
}

Result<ScriptLiteralValue> BindCVarLiteral(void* context, const ScriptLiteralRequest& request,
                                           StringBuilderBase& reason) noexcept {
    using Out = Result<ScriptLiteralValue>;
    const config::ConfigContext* settings = SettingsOf(context);
    if (settings == nullptr) {
        reason.Append(NoSettingsReason);
        return Out::Failure(ErrorCode::WrongContext);
    }

    if (!request.namedArguments.IsEmpty()) {
        reason.Append("a CVar literal takes no named arguments");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const StringView typeName = TypeArgumentOf(request.type);
    const CVarScriptType wanted = ScriptTypeNamed(typeName);
    if (wanted == CVarScriptType::None) {
        reason.AppendFormat("CVarRef<{}> is not readable from Sparks (bool, int, float or string)",
                            typeName);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ValueKind kind = ValueKind::Opaque;
    auto found =
        static_cast<ScriptCVarSupport*>(context)->LinkVariable(*settings, request.text, kind);
    if (!found) {
        if (found.Error() == ErrorCode::NotFound) {
            reason.AppendFormat("unknown CVar '{}'", request.text);
        } else {
            reason.AppendFormat("CVar '{}' could not be looked up: {}", request.text,
                                ErrorCodeName(found.Error()));
        }

        return Out::Failure(found.Error());
    }

    const CVarScriptType held = ScriptTypeOfKind(kind);
    if (held == CVarScriptType::None) {
        reason.AppendFormat("CVar '{}' holds {}, which Sparks reads as no type", request.text,
                            KindName(kind));
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (held != wanted) {
        reason.AppendFormat("CVar '{}' holds {}, not {}", request.text, KindName(kind), typeName);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ScriptLiteralValue value;
    value.value = found.Value().value;
    value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
    value.slots = 1;
    return Out::Success(value);
}

sparks::VmFaultKind MakeCVarLiteral(void*, uint64 value, sparks::VmHostCall& call) noexcept {
    if (call.Refs().Size() < 1 || !IndexOfValue(value).IsValid()) {
        return sparks::VmFaultKind::ContractViolation; // bind가 정한 번호다 — 계약 위반
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::CVar, value);
    return sparks::VmFaultKind::None;
}

bool IsKnownCVar(void* context, uint64 index) noexcept {
    const config::ConfigContext* settings = SettingsOf(context);
    const cvar::Index number = IndexOfValue(index);
    return settings != nullptr && number.IsValid() &&
           static_cast<ScriptCVarSupport*>(context)->LinkedKind(*settings, number) !=
               ValueKind::Opaque;
}

Result<uint64> BindCVarValue(void* context, StringView name, StringView descriptor, TypeId,
                             StringBuilderBase& reason) noexcept {
    if (HeadOf(name) != CVarValueName) {
        reason.Append("the script session has no CVar function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    CVarScriptType type = CVarScriptType::None;
    for (const CVarScriptTypeEntry& entry : CVarScriptTypes) {
        if (entry.valueDescriptor == descriptor) {
            type = entry.type;
        }
    }

    if (type == CVarScriptType::None) {
        reason.AppendFormat("descriptor '{}' is not a CVarRef<T>.Value signature (x>b, x>i64, "
                            "x>f64 or x>s)",
                            descriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (SettingsOf(context) == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(static_cast<uint64>(type));
}

// 게임 lane에 묶인 snapshot이다(Sync가 다시 묶는다 — 한 스크립트 단계 안에서는 같다, d-D6).
const config::ConfigSnapshot* BoundSnapshot() noexcept {
    return config::detail::CurrentBinding().snapshot;
}

// `CVarRef<T>.Value` — 이 스레드에 묶인 snapshot의 World 범위 값이다(d-D6). 칸이 없거나 종류가
// 링크 때와 다르면 Error 로그 뒤 0 값이다(계약 위반 — 링크 때 맞췄다).
sparks::VmFaultKind CallCVarValue(void* context, uint64 value, sparks::VmHostCall& call) noexcept {
    const auto type = static_cast<CVarScriptType>(value);
    const bool text = type == CVarScriptType::String;
    if (call.Refs().Size() < 1 || (text ? call.Buffers().Size() < 1 : call.Scalars().Size() < 1)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const uint64 receiver = call.Refs()[0];
    const cvar::Index index = ScriptHostValueKindOf(receiver) == ScriptHostValueKind::CVar
                                  ? IndexOfValue(ScriptHostValueIndexOf(receiver))
                                  : cvar::Index{};
    if (!index.IsValid()) {
        Log::Error(LogScriptWorld,
                   "CVarRef.Value got a receiver ({Value}) that is not a CVar reference", receiver);
        return sparks::VmFaultKind::ContractViolation;
    }

    World* world = SettingsWorldOf(context);
    const config::ConfigSnapshot* snapshot = BoundSnapshot();
    const cvar::CVarScopeId scope = world != nullptr ? world->CVarScope() : cvar::CVarScopeId{};
    const ValueKind kind =
        snapshot != nullptr ? cvar::DynamicKind(*snapshot, index) : ValueKind::Opaque;
    if (ScriptTypeOfKind(kind) != type) {
        Log::Error(LogScriptWorld,
                   "CVarRef.Value found {Kind} for CVar #{Index} where the link saw {Type}; the "
                   "script reads the zero value",
                   snapshot != nullptr ? KindName(kind) : StringView("no bound settings snapshot"),
                   index.value, ScriptTypeName(type));
        if (!text) {
            call.Scalars()[0] = 0;
            return sparks::VmFaultKind::None;
        }
    }

    switch (type) {
    case CVarScriptType::Bool:
        call.Scalars()[0] = cvar::ReadDynamicScoped<bool>(*snapshot, index, scope, false) ? 1 : 0;
        return sparks::VmFaultKind::None;
    case CVarScriptType::Int: {
        const int64 read = kind == ValueKind::Int32
                               ? int64(cvar::ReadDynamicScoped<int32>(*snapshot, index, scope, 0))
                               : cvar::ReadDynamicScoped<int64>(*snapshot, index, scope, 0);
        call.Scalars()[0] = platform::BitCast<uint64>(read);
        return sparks::VmFaultKind::None;
    }
    case CVarScriptType::Float: {
        const double read =
            kind == ValueKind::Float32
                ? double(cvar::ReadDynamicScoped<float>(*snapshot, index, scope, 0.f))
                : cvar::ReadDynamicScoped<double>(*snapshot, index, scope, 0.0);
        call.Scalars()[0] = platform::BitCast<uint64>(read);
        return sparks::VmFaultKind::None;
    }
    case CVarScriptType::String: {
        const StringView read = ScriptTypeOfKind(kind) == type
                                    ? cvar::ReadDynamicScoped<String>(*snapshot, index, scope, "")
                                    : StringView();
        auto made = call.Execution().NewString(read);
        if (!made) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                               : sparks::VmFaultKind::ContractViolation;
    }
    default:
        return sparks::VmFaultKind::ContractViolation;
    }
}

Result<uint64> BindCVarFind(void* context, StringView name, StringView descriptor, TypeId,
                            StringBuilderBase& reason) noexcept {
    const StringView typeName = TypeArgumentOf(name);
    if (HeadOf(name) != CVarFindName) {
        reason.Append("the script session has no CVar function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    const CVarScriptType type = ScriptTypeNamed(typeName);
    if (type == CVarScriptType::None) {
        reason.AppendFormat(
            "CVars.Find<{}> is not readable from Sparks (bool, int, float or string)", typeName);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (descriptor != CVarFindDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            CVarFindDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (SettingsOf(context) == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(static_cast<uint64>(type));
}

// `CVars.Find<T>(s)` — 이름의 변수가 있고 칸 종류가 T면 그 참조, 아니면 null이다(fault가 아니다,
// d-D7).
sparks::VmFaultKind CallCVarFind(void* context, uint64 value, sparks::VmHostCall& call) noexcept {
    const config::ConfigContext* settings = SettingsOf(context);
    if (settings == nullptr || call.Buffers().Size() < 1 || call.Refs().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    call.Refs()[0] = 0;
    auto found = settings->FindVariable(sparks::VmStringOf(call.Buffers()[0]));
    const config::ConfigSnapshot* snapshot = BoundSnapshot();
    if (!found || snapshot == nullptr) {
        return sparks::VmFaultKind::None;
    }

    if (ScriptTypeOfKind(cvar::DynamicKind(*snapshot, found.Value())) ==
        static_cast<CVarScriptType>(value)) {
        call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::CVar, found.Value().value);
    }

    return sparks::VmFaultKind::None;
}

// `on CVars.Changed()`(d3-D5): 서술자 `x>void`만, 설정 문맥이 없으면 링크 거부다.
Result<uint64> BindCVarChanged(void* context, StringView name, StringView descriptor,
                               StringBuilderBase& reason) noexcept {
    if (name != CVarChangedName) {
        reason.Append("the script session has no CVar event with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != CVarChangedDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the CVars.Changed signature '{}'",
                            descriptor, CVarChangedDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (SettingsOf(context) == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success(CVarChangedValue);
}

Guid GuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

// `@cvar` 종류의 Config 값 타입이다(d4-D3: bool→Bool, int→Int64, float→Double, string→String).
config::ConsoleValueType ConsoleTypeOf(sparks::BytecodeCVarKind kind) noexcept {
    switch (kind) {
    case sparks::BytecodeCVarKind::Bool:
        return config::ConsoleValueType::Bool;
    case sparks::BytecodeCVarKind::Int:
        return config::ConsoleValueType::Int64;
    case sparks::BytecodeCVarKind::Float:
        return config::ConsoleValueType::Double;
    default:
        return config::ConsoleValueType::String;
    }
}

// 링크 거부 사유 머리다("@cvar field 'Keeper.Rate' could not register CVar 'game.keeper.rate'").
void AppendCVarHead(StringBuilderBase& reason, const sparks::BytecodeModule& module,
                    const sparks::BytecodeCVar& cvar) noexcept {
    reason.AppendFormat("@cvar field '{}.{}' could not register CVar '{}'",
                        module.String(module.classes[cvar.classIndex].name),
                        module.String(module.classFields[cvar.field].name),
                        module.String(cvar.name));
}

} // namespace

ScriptCVarSupport::ScriptCVarSupport(ScriptSession& session, Allocator& allocator) noexcept
    : session_(&session), allocator_(&allocator), bindings_(allocator), mirrors_(allocator),
      services_(allocator), settingsTypes_(allocator), variables_(allocator) {
}

ScriptCVarSupport::~ScriptCVarSupport() {
    Unwatch();
}

const ScriptCVarSupport* ScriptCVarSupport::LinkAnswers() const noexcept {
    const ScriptSession* linked = session_->linkAnswers_;
    return linked != nullptr && linked->runtime_ && linked->cvars_ &&
                   linked->LinkSettings() == session_->LinkSettings()
               ? linked->cvars_.Get()
               : nullptr;
}

Result<cvar::Index> ScriptCVarSupport::LinkVariable(const config::ConfigContext& settings,
                                                    StringView name, ValueKind& kind) noexcept {
    using Out = Result<cvar::Index>;
    if (const ScriptCVarSupport* linked = LinkAnswers()) {
        for (const LinkedVariable& answer : linked->variables_) {
            if (answer.name.View() == name) {
                kind = answer.kind;
                return Out::Success(answer.index);
            }
        }

        return Out::Failure(ErrorCode::NotFound);
    }

    auto found = settings.FindVariable(name);
    if (!found) {
        return found;
    }

    kind = LinkKind(settings, found.Value());
    for (LinkedVariable& known : variables_) {
        if (known.name.View() == name) {
            // 다시 링크했다(reload) — 답을 맞춘다.
            known.index = found.Value();
            known.kind = kind;
            return found;
        }
    }

    LinkedVariable answer(*allocator_);
    answer.index = found.Value();
    answer.kind = kind;
    Result<void> kept = answer.name.TryAssign(name);
    if (kept) {
        kept = variables_.TryPushBack(Move(answer));
    }

    return kept ? Move(found) : Out::Failure(kept.Error());
}

ValueKind ScriptCVarSupport::LinkedKind(const config::ConfigContext& settings,
                                        cvar::Index index) const noexcept {
    const ScriptCVarSupport* linked = LinkAnswers();
    if (linked == nullptr) {
        return LinkKind(settings, index);
    }

    for (const LinkedVariable& answer : linked->variables_) {
        if (answer.index.value == index.value) {
            return answer.kind;
        }
    }

    return ValueKind::Opaque;
}

Result<void> ScriptCVarSupport::Install(ScriptRuntime& runtime) noexcept {
    // 앞 runtime의 묶음은 그 runtime을 닫을 때 끊기 통지로 모두 빠졌어야 한다.
    if (!bindings_.IsEmpty()) {
        Log::Error(LogScriptWorld,
                   "Built-in CVar support still had {Count} CVars.Changed bindings from a closed "
                   "script runtime (a disconnect notice was missed); they are dropped",
                   bindings_.Size());
        bindings_.Clear();
    }

    // 새 runtime은 모듈을 처음부터 다시 링크한다(등록이 거울 항목을 다시 만든다).
    mirrors_.Clear();
    services_.Clear();
    settingsTypes_.Clear();
    variables_.Clear();
    const ScriptLiteralProvider literal{CVarLiteralKind, this, &BindCVarLiteral, &MakeCVarLiteral};
    if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
        return registered;
    }

    const ScriptLanguageFunction value{CVarValueName, this, &BindCVarValue, &CallCVarValue,
                                       ScriptAccess::World};
    if (auto registered = runtime.RegisterLanguageFunction(value); !registered) {
        return registered;
    }

    const ScriptLanguageFunction find{CVarFindName, this, &BindCVarFind, &CallCVarFind,
                                      ScriptAccess::World};
    if (auto registered = runtime.RegisterLanguageFunction(find); !registered) {
        return registered;
    }

    const ScriptLanguageFunction settings{SettingsGetName, this, &BindSettingsGet, &CallSettingsGet,
                                          ScriptAccess::Configuration};
    if (auto registered = runtime.RegisterLanguageFunction(settings); !registered) {
        return registered;
    }

    const ScriptLanguageEvent changed{CVarChangedName, this,        &BindCVarChanged,
                                      &Connect,        &Disconnect, ScriptAccess::World};
    if (auto registered = runtime.RegisterLanguageEvent(changed); !registered) {
        return registered;
    }

    return runtime.RegisterHostValueKind(ScriptHostValueKind::CVar, &IsKnownCVar, this);
}

// `Settings.Get<T>()`(d5-D3): 서술자 `>st`만, T는 설정 문맥에 등록한 설정 struct이고 host 배치가
// 있어야 한다.
Result<uint64> ScriptCVarSupport::BindSettingsGet(void* context, StringView name,
                                                  StringView descriptor, TypeId typeArgument,
                                                  StringBuilderBase& reason) noexcept {
    auto& self = *static_cast<ScriptCVarSupport*>(context);
    const StringView typeName = TypeArgumentOf(name);
    if (HeadOf(name) != SettingsGetName) {
        reason.Append("the script session has no settings function with this name");
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (descriptor != SettingsGetDescriptor) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            SettingsGetDescriptor);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (typeArgument == TypeId{}) {
        reason.Append("the type argument has no stable ID");
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const config::ConfigContext* settings = SettingsOf(context);
    if (settings == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    bool registered = false;
    if (const ScriptCVarSupport* linked = self.LinkAnswers()) {
        for (const SettingsType& entry : linked->settingsTypes_) {
            registered = registered || entry.type == typeArgument;
        }
    } else {
        registered = settings->FindSettings(typeArgument) != nullptr;
    }

    if (!registered) {
        reason.AppendFormat("'{}' is not a settings struct of the World's settings context",
                            typeName);
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    ScriptRuntime* runtime = self.Session().Runtime();
    if (runtime == nullptr) {
        reason.Append("the script session has no runtime to link into");
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    if (auto layout = runtime->Host().StructLayoutIndex(typeArgument); !layout) {
        reason.AppendFormat("'{}' has no script layout", typeName);
        return Result<uint64>::Failure(layout.Error());
    }

    for (usize at = 0; at < self.settingsTypes_.Size(); ++at) {
        if (self.settingsTypes_[at].type == typeArgument) {
            return Result<uint64>::Success(at);
        }
    }

    SettingsType entry(*self.allocator_);
    entry.type = typeArgument;
    if (auto assigned = entry.name.TryAssign(typeName); !assigned) {
        return Result<uint64>::Failure(assigned.Error());
    }

    if (auto pushed = self.settingsTypes_.TryPushBack(Move(entry)); !pushed) {
        return Result<uint64>::Failure(pushed.Error());
    }

    return Result<uint64>::Success(self.settingsTypes_.Size() - 1);
}

// `Settings.Get<T>()`(d5-D4) — 설정 문맥의 현재 값(마지막 Sync 결과)을 VM struct로 복사한다.
sparks::VmFaultKind ScriptCVarSupport::CallSettingsGet(void* context, uint64 value,
                                                       sparks::VmHostCall& call) noexcept {
    auto& self = *static_cast<ScriptCVarSupport*>(context);
    if (value >= self.settingsTypes_.Size() || call.Buffers().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    const SettingsType& entry = self.settingsTypes_[value];
    const config::ConfigContext* settings = SettingsOf(context);
    const void* current = settings != nullptr ? settings->FindSettings(entry.type) : nullptr;
    ScriptRuntime* runtime = self.Session().Runtime();
    if (current == nullptr || runtime == nullptr) {
        Log::Error(LogScriptWorld,
                   "Settings.Get<{Type}> found no settings struct in the World's settings context "
                   "although the link checked it",
                   entry.name.View());
        return sparks::VmFaultKind::ContractViolation;
    }

    auto made = runtime->Host().StructValueToVm(call.Execution(), entry.type, current);
    if (!made) {
        if (made.Error() == ErrorCode::OutOfMemory) {
            call.Fail(made.Error());
            return sparks::VmFaultKind::None;
        }

        Log::Error(LogScriptWorld,
                   "Settings.Get<{Type}> could not copy the settings value: {Error}",
                   entry.name.View(), ErrorCodeName(made.Error()));
        return sparks::VmFaultKind::ContractViolation;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

Result<void> ScriptCVarSupport::Watch(World& world) noexcept {
    Unwatch();
    config::ConfigContext* settings = world.Settings();
    if (settings == nullptr) {
        return Result<void>::Success();
    }

    ScriptCVarSupport* self = this;
    auto added = settings->OnSynced().TryAddLambda(
        [self](const config::SyncChanges& changes) noexcept { self->OnSynced(changes); });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    watched_ = settings;
    scope_ = world.CVarScope();
    synced_ = added.Value();
    baseline_ = settings->Acquire();
    return Result<void>::Success();
}

void ScriptCVarSupport::Unwatch() noexcept {
    if (watched_ == nullptr) {
        return;
    }

    static_cast<void>(watched_->OnSynced().Remove(synced_));
    watched_ = nullptr;
    scope_ = cvar::CVarScopeId{};
    synced_ = DelegateHandle();
    baseline_.Reset();
    services_.Clear();
}

Result<void> ScriptCVarSupport::RegisterEntry(config::ConfigContext& settings,
                                              const sparks::BytecodeModule& module, uint32 entry,
                                              cvar::Index& out,
                                              StringBuilderBase& reason) noexcept {
    const sparks::BytecodeCVar& cvar = module.cvars[entry];
    config::DynamicVarDefinition definition;
    definition.name = module.String(cvar.name);
    definition.help = module.String(cvar.help);
    definition.type = ConsoleTypeOf(cvar.kind);
    definition.hasRange = cvar.rangeFlags != 0;
    // 한쪽만 쓴 범위의 다른 끝은 그 타입의 끝이다(Config 범위는 닫힌 두 끝).
    const bool integer = cvar.kind == sparks::BytecodeCVarKind::Int;
    const double lowest = integer ? Int64RangeBottom : -NumericLimits<double>::Max();
    const double highest = integer ? Int64RangeTop : NumericLimits<double>::Max();
    definition.minimum = (cvar.rangeFlags & sparks::BytecodeCVarMinSet) != 0 ? cvar.min : lowest;
    definition.maximum = (cvar.rangeFlags & sparks::BytecodeCVarMaxSet) != 0 ? cvar.max : highest;
    StringBuilder<DefaultTextBytes> text(*allocator_);
    switch (cvar.kind) {
    case sparks::BytecodeCVarKind::Bool:
        text.Append(cvar.defaultValue != 0 ? "true" : "false");
        break;
    case sparks::BytecodeCVarKind::Int:
        text.AppendFormat("{}", static_cast<int64>(cvar.defaultValue));
        break;
    case sparks::BytecodeCVarKind::Float:
        text.AppendFormat("{}", platform::BitCast<double>(cvar.defaultValue)); // 최단 왕복
        break;
    default:
        break;
    }

    if (text.HasFailed()) {
        return Result<void>::Failure(text.Status().Error());
    }

    definition.defaultValue = cvar.kind == sparks::BytecodeCVarKind::String
                                  ? module.String(static_cast<uint32>(cvar.defaultValue))
                                  : text.View();
    auto registered = settings.RegisterDynamic(definition);
    if (registered) {
        out = registered.Value();
        return Result<void>::Success();
    }

    // 같은 이름·같은 종류(다른 모듈·다시 묶기·reload)는 그 번호를 쓴다(정의 차이는 보지 않는다 —
    // Config에 해제·갱신이 없다). 이름이 콘솔 명령이면 변수로 찾지 못한다.
    if (registered.Error() == ErrorCode::AlreadyExists) {
        if (auto found = settings.FindVariable(definition.name); found) {
            out = found.Value();
            return Result<void>::Success();
        }
    }

    AppendCVarHead(reason, module, cvar);
    reason.AppendFormat(": {}", ErrorCodeName(registered.Error()));
    return Result<void>::Failure(registered.Error());
}

Result<void> ScriptCVarSupport::RegisterModule(const sparks::BytecodeModule& module,
                                               StringBuilderBase& reason) noexcept {
    if (module.cvars.IsEmpty()) {
        return Result<void>::Success();
    }

    config::ConfigContext* settings = SettingsOf(this);
    if (settings == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto reserved = mirrors_.TryReserve(mirrors_.Size() + module.cvars.Size()); !reserved) {
        return reserved;
    }

    const ScriptCVarSupport* linked = LinkAnswers();
    const usize first = mirrors_.Size();
    for (uint32 entry = 0; entry < module.cvars.Size(); ++entry) {
        const sparks::BytecodeCVar& cvar = module.cvars[entry];
        const sparks::BytecodeStableId owner = module.classes[cvar.classIndex].id;
        const sparks::BytecodeStableId field = module.classFields[cvar.field].id;
        if (owner.IsZero() || field.IsZero()) {
            AppendCVarHead(reason, module, cvar);
            reason.Append(": the field has no manifest id to mirror the value into");
            static_cast<void>(mirrors_.TryResize(first));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        FieldMirror mirror;
        mirror.module = &module;
        mirror.entry = entry;
        mirror.owner = GuidOf(owner);
        mirror.field = GuidOf(field);
        if (linked != nullptr) {
            // 답을 빌려 준 session이 같은 모듈 객체를 이미 등록했다.
            const FieldMirror* known = nullptr;
            for (const FieldMirror& candidate : linked->mirrors_) {
                if (candidate.module == &module && candidate.entry == entry) {
                    known = &candidate;
                    break;
                }
            }

            if (known == nullptr) {
                AppendCVarHead(reason, module, cvar);
                reason.Append(": the session it joins did not register it");
                static_cast<void>(mirrors_.TryResize(first));
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            mirror.index = known->index;
        } else if (auto registered = RegisterEntry(*settings, module, entry, mirror.index, reason);
                   !registered) {
            static_cast<void>(mirrors_.TryResize(first));
            return registered;
        }

        static_cast<void>(mirrors_.TryPushBack(mirror)); // 자리를 잡았다
    }

    return Result<void>::Success();
}

void ScriptCVarSupport::DropModule(const sparks::BytecodeModule& module) noexcept {
    for (usize at = mirrors_.Size(); at > 0; --at) {
        if (mirrors_[at - 1].module == &module) {
            static_cast<void>(mirrors_.TryRemoveAt(at - 1));
        }
    }
}

Result<void> ScriptCVarSupport::Reregister(StringBuilderBase& reason) noexcept {
    if (mirrors_.IsEmpty() && settingsTypes_.IsEmpty()) {
        return Result<void>::Success();
    }

    config::ConfigContext* settings = SettingsOf(this);
    if (settings == nullptr) {
        reason.Append(NoSettingsReason);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (FieldMirror& mirror : mirrors_) {
        if (auto registered =
                RegisterEntry(*settings, *mirror.module, mirror.entry, mirror.index, reason);
            !registered) {
            return registered;
        }
    }

    // 링크한 `Settings.Get<T>`의 T가 새 문맥에도 있어야 한다(d5-D5).
    for (const SettingsType& entry : settingsTypes_) {
        if (settings->FindSettings(entry.type) == nullptr) {
            reason.AppendFormat(
                "'Settings.Get<{}>': '{}' is not a settings struct of the World's settings context",
                entry.name.View(), entry.name.View());
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptCVarSupport::MirrorService(ObjectHandle service, TypeId type) noexcept {
    World* world = SettingsWorldOf(this);
    if (mirrors_.IsEmpty() || world == nullptr || world->Settings() == nullptr) {
        return Result<void>::Success();
    }

    // 이 클래스 사슬에 거울 필드가 있는 service만 둔다.
    bool mirrored = false;
    for (const FieldMirror& mirror : mirrors_) {
        auto derived = world->Objects().Types().IsA(type, mirror.owner);
        mirrored = mirrored || (derived && derived.Value());
    }

    if (!mirrored) {
        return Result<void>::Success();
    }

    if (auto pushed = services_.TryPushBack(MirroredService{service, type}); !pushed) {
        return pushed;
    }

    const SharedPtr<const config::ConfigSnapshot> snapshot = world->Settings()->Acquire();
    if (snapshot && !WriteMirrors(services_[services_.Size() - 1], *snapshot)) {
        static_cast<void>(services_.TryRemoveAt(services_.Size() - 1));
    }

    return Result<void>::Success();
}

bool ScriptCVarSupport::WriteMirrors(const MirroredService& service,
                                     const config::ConfigSnapshot& snapshot) noexcept {
    World* world = SettingsWorldOf(this);
    if (world == nullptr) {
        return false;
    }

    const cvar::CVarScopeId scope = world->CVarScope();
    ObjectRegistry& registry = world->Objects();
    const ObjectAccessContext access = world->Access();
    for (const FieldMirror& mirror : mirrors_) {
        auto derived = registry.Types().IsA(service.type, mirror.owner);
        if (!derived || !derived.Value()) {
            continue;
        }

        const sparks::BytecodeModule& module = *mirror.module;
        const sparks::BytecodeCVar& cvar = module.cvars[mirror.entry];
        const PathStep step{mirror.field};
        const PropertyPath path{Span<const PathStep>(&step, 1)};
        FieldValue current(*allocator_);
        if (auto read = PathRead(registry, access, service.object, path, current); !read) {
            Log::Error(LogScriptWorld,
                       "@cvar mirror could not read field {Class}.{Field} of a world service "
                       "({Error}); the service gets no more CVar values",
                       module.String(module.classes[cvar.classIndex].name),
                       module.String(module.classFields[cvar.field].name),
                       ErrorCodeName(read.Error()));
            return false;
        }

        FieldValue next(*allocator_);
        bool same = false;
        switch (cvar.kind) {
        case sparks::BytecodeCVarKind::Bool:
            next.kind = ValueKind::Bool;
            next.boolean = cvar::ReadDynamicScoped<bool>(snapshot, mirror.index, scope, false);
            same = current.kind == next.kind && current.boolean == next.boolean;
            break;
        case sparks::BytecodeCVarKind::Int:
            next.kind = ValueKind::Int64;
            next.signedInteger = cvar::ReadDynamicScoped<int64>(snapshot, mirror.index, scope, 0);
            same = current.kind == next.kind && current.signedInteger == next.signedInteger;
            break;
        case sparks::BytecodeCVarKind::Float:
            next.kind = ValueKind::Float64;
            next.float64 = cvar::ReadDynamicScoped<double>(snapshot, mirror.index, scope, 0.0);
            same = current.kind == next.kind && current.float64 == next.float64;
            break;
        default: {
            next.kind = ValueKind::Utf8String;
            const StringView text =
                cvar::ReadDynamicScoped<String>(snapshot, mirror.index, scope, "");
            if (auto assigned = next.string.TryAssign(text); !assigned) {
                Log::Error(LogScriptWorld,
                           "@cvar mirror could not copy CVar '{Name}' ({Error}); field "
                           "{Class}.{Field} keeps its previous value",
                           module.String(cvar.name), ErrorCodeName(assigned.Error()),
                           module.String(module.classes[cvar.classIndex].name),
                           module.String(module.classFields[cvar.field].name));
                continue;
            }

            same = current.kind == next.kind && current.string.View() == text;
            break;
        }
        }

        if (same) {
            continue;
        }

        // 엔진 경로 쓰기라 값이 바뀐 필드의 `Changed`가 다음 스크립트 단계에 간다. 실패는 계약
        // 위반이다(등록·종류를 링크 때 맞췄다).
        if (auto written = PathWrite(registry, access, service.object, path, next); !written) {
            Log::Error(
                LogScriptWorld,
                "@cvar mirror could not write CVar '{Name}' into {Class}.{Field} ({Error}); "
                "the field keeps its previous value",
                module.String(cvar.name), module.String(module.classes[cvar.classIndex].name),
                module.String(module.classFields[cvar.field].name), ErrorCodeName(written.Error()));
        }
    }

    return true;
}

usize ScriptCVarSupport::FindBinding(uint64 subscriber) const noexcept {
    for (usize at = 0; at < bindings_.Size(); ++at) {
        if (bindings_[at].subscriber == subscriber) {
            return at;
        }
    }

    return bindings_.Size();
}

Result<void> ScriptCVarSupport::Connect(void* context, uint64, uint64 publisher, uint64 subscriber,
                                        const sparks::VmEventKey& key) noexcept {
    ScriptCVarSupport& support = *static_cast<ScriptCVarSupport*>(context);
    if (publisher != subscriber || subscriber == 0) {
        // 계약 위반이다(d3-D2 — 경로 마디가 없어 발행자는 구독 instance 자신이다) — 묶지 않는다.
        Log::Error(LogScriptWorld,
                   "CVars.Changed got a publisher ({Publisher}) that is not its subscribing "
                   "script instance ({Subscriber}); the handler is not bound",
                   publisher, subscriber);
        return Result<void>::Success();
    }

    const usize existing = support.FindBinding(subscriber);
    if (existing < support.bindings_.Size()) {
        ++support.bindings_[existing].count;
        return Result<void>::Success();
    }

    Binding binding;
    binding.subscriber = subscriber;
    binding.count = 1;
    binding.key = key;
    return support.bindings_.TryPushBack(binding);
}

void ScriptCVarSupport::Disconnect(void* context, uint64, uint64, uint64 subscriber) noexcept {
    ScriptCVarSupport& support = *static_cast<ScriptCVarSupport*>(context);
    const usize index = support.FindBinding(subscriber);
    if (index == support.bindings_.Size()) {
        return; // 묶지 않은 연결(계약 위반 — 연결 때 알렸다)
    }

    if (--support.bindings_[index].count == 0) {
        static_cast<void>(support.bindings_.TryRemoveAtSwap(index));
    }
}

// Sync 한 번의 바뀜 판정과 전달이다(d3-D4·D5). World 범위가 가린 Global 변경은 World에서 보이지
// 않는다. 기준 snapshot은 묶음이 없어도 늘 새 것으로 바꾼다(다음 판정의 비교 기준).
void ScriptCVarSupport::OnSynced(const config::SyncChanges& changes) noexcept {
    SharedPtr<const config::ConfigSnapshot> current = watched_->Acquire();
    bool changed = false;
    if (current) {
        for (const cvar::Index index : changes.variables) {
            const config::CVarText* text = nullptr;
            if (scope_.IsGlobal() ||
                current->FindScopedSlot(scope_.value, index.value, text) == nullptr) {
                changed = true;
                break;
            }
        }

        changed = changed || (baseline_ && cvar::ScopeValuesDiffer(*baseline_, *current, scope_));
    }

    baseline_ = Move(current);
    ScriptRuntime* runtime = session_->Runtime();
    if (!changed || runtime == nullptr) {
        return;
    }

    // `@cvar` 거울을 먼저 쓴다(d4-D4 — 같은 Sync의 `on CVars.Changed()`가 새 값을 읽는다). 닿지
    // 못한 service는 목록에서 뺀다(원인 로그).
    if (baseline_) {
        for (usize at = services_.Size(); at > 0; --at) {
            if (!WriteMirrors(services_[at - 1], *baseline_)) {
                static_cast<void>(services_.TryRemoveAt(at - 1));
            }
        }
    }

    // Sync는 스크립트 실행 밖이라 항목은 inbox에 들어가고 다음 스크립트 단계가 준다. 붙지 않은
    // 구독자는 끊기 통지를 놓친 것이다. 상한·할당 실패는 VM이 버림 수에 센다.
    for (const Binding& binding : bindings_) {
        auto posted = runtime->Session().PostNativeTo(binding.subscriber, binding.subscriber,
                                                      binding.key, {}, {}, {});
        if (!posted && posted.Error() == ErrorCode::NotFound) {
            Log::Error(LogScriptWorld,
                       "CVars.Changed has a binding for a script instance ({Value}) that is not "
                       "attached (the disconnect notice was missed)",
                       binding.subscriber);
        }
    }
}

} // namespace rocks::detail
