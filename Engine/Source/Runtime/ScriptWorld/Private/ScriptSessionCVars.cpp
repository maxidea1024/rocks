#include "ScriptSessionCVars.h"

#include <Base/NumericLimits.h>
#include <Config/CVarHandle.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigSnapshot.h>
#include <Core/Error.h>
#include <Meta/TypeSchema.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptWorldLog.h"

// script session의 내장 CVar 지원 구현이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D2–D7).
namespace rocks::detail {

namespace {

constexpr StringView CVarLiteralKind = "CVarRef";
constexpr StringView CVarValueName = "CVarRef.Value";
constexpr StringView CVarFindName = "CVars.Find";
// `CVars.Find<T>(s): CVarRef<T>?`의 서술자다(인자 string Buf 1, 결과 `?<x>` Ref 1 — null은 없음).
constexpr StringView CVarFindDescriptor = "s>?<x>";
constexpr StringView NoSettingsReason = "the World has no settings context";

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
    return *static_cast<ScriptSession*>(context);
}

World* SettingsWorldOf(void* context) noexcept {
    return SessionOf(context).SettingsWorld();
}

config::ConfigContext* SettingsOf(void* context) noexcept {
    World* world = SettingsWorldOf(context);
    return world != nullptr ? world->Settings() : nullptr;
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

    auto found = settings->FindVariable(request.text);
    if (!found) {
        reason.AppendFormat("unknown CVar '{}'", request.text);
        return Out::Failure(found.Error() == ErrorCode::NotFound ? ErrorCode::NotFound
                                                                 : found.Error());
    }

    const ValueKind kind = LinkKind(*settings, found.Value());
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
           LinkKind(*settings, number) != ValueKind::Opaque;
}

Result<uint64> BindCVarValue(void* context, StringView name, StringView descriptor,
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

Result<uint64> BindCVarFind(void* context, StringView name, StringView descriptor,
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

} // namespace

Result<void> InstallScriptCVars(ScriptSession& session, ScriptRuntime& runtime) noexcept {
    const ScriptLiteralProvider literal{CVarLiteralKind, &session, &BindCVarLiteral,
                                        &MakeCVarLiteral};
    if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
        return registered;
    }

    const ScriptLanguageFunction value{CVarValueName, &session, &BindCVarValue, &CallCVarValue};
    if (auto registered = runtime.RegisterLanguageFunction(value); !registered) {
        return registered;
    }

    const ScriptLanguageFunction find{CVarFindName, &session, &BindCVarFind, &CallCVarFind};
    if (auto registered = runtime.RegisterLanguageFunction(find); !registered) {
        return registered;
    }

    return runtime.RegisterHostValueKind(ScriptHostValueKind::CVar, &IsKnownCVar, &session);
}

} // namespace rocks::detail
