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

// script session의 내장 CVar 지원 구현이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D2–D7,
// 25.6절 d3-D4·D5).
namespace rocks::detail {

namespace {

constexpr StringView CVarLiteralKind = "CVarRef";
constexpr StringView CVarValueName = "CVarRef.Value";
constexpr StringView CVarFindName = "CVars.Find";
// `CVars.Find<T>(s): CVarRef<T>?`의 서술자다(인자 string Buf 1, 결과 `?<x>` Ref 1 — null은 없음).
constexpr StringView CVarFindDescriptor = "s>?<x>";
constexpr StringView NoSettingsReason = "the World has no settings context";
constexpr StringView CVarChangedName = "CVars.Changed";
// `on CVars.Changed()`의 서술자다(발행자 `x` — 구독 instance 자신, 인자 없음 — d3-D2).
constexpr StringView CVarChangedDescriptor = "x>void";
// 언어 이벤트 묶음 값이다(이벤트가 하나라 고정 — 0은 쓰지 않는다).
constexpr uint64 CVarChangedValue = 1;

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

} // namespace

ScriptCVarSupport::ScriptCVarSupport(ScriptSession& session, Allocator& allocator) noexcept
    : session_(&session), bindings_(allocator) {
}

ScriptCVarSupport::~ScriptCVarSupport() {
    Unwatch();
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

    const ScriptLiteralProvider literal{CVarLiteralKind, this, &BindCVarLiteral, &MakeCVarLiteral};
    if (auto registered = runtime.RegisterLiteralProvider(literal); !registered) {
        return registered;
    }

    const ScriptLanguageFunction value{CVarValueName, this, &BindCVarValue, &CallCVarValue};
    if (auto registered = runtime.RegisterLanguageFunction(value); !registered) {
        return registered;
    }

    const ScriptLanguageFunction find{CVarFindName, this, &BindCVarFind, &CallCVarFind};
    if (auto registered = runtime.RegisterLanguageFunction(find); !registered) {
        return registered;
    }

    const ScriptLanguageEvent changed{CVarChangedName, this, &BindCVarChanged, &Connect,
                                      &Disconnect};
    if (auto registered = runtime.RegisterLanguageEvent(changed); !registered) {
        return registered;
    }

    return runtime.RegisterHostValueKind(ScriptHostValueKind::CVar, &IsKnownCVar, this);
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
