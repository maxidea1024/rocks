#include <ScriptRuntime/ScriptHost.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <SparksVm/Vm.h>

// 리터럴 공급자·host 언어 함수 표다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22절 a-D4): VM 링크의
// Literal·LanguageFunction 참조를 내장 Tag(ScriptHostTags.cpp) 또는 runtime이 등록한 공급자로 묶고,
// 공급자가 없으면 그 종류를 맡는 단계 이름과 함께 거부한다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptHostLiterals{"ScriptHost"};

// 공급자 사유를 모으는 글자 크기다(한 줄 — 넘치면 잘린 채 쓴다).
constexpr usize ProviderReasonBytes = 256;

// `<` 앞 머리다(`Soft<DataAsset>` → `Soft`, `CVars.Find<int>` → `CVars.Find`).
StringView LiteralHead(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == '<') {
            return StringView(name.Data(), at);
        }
    }

    return name;
}

// 공급자 없는 리터럴 종류를 맡는 단계다(17장 21.2절 표). target은 `Asset(...)` 리터럴의 대상 에셋
// 타입이다(25장 29.16절 a3c2-D2).
const char* LiteralStage(StringView kind, TypeId target) noexcept {
    if (kind == "Soft") {
        return "registered by the ScriptAssets bridge";
    }

    if (target != TypeId{}) {
        return "hard asset references are registered by the ScriptAssets bridge";
    }

    if (kind == "Text") {
        return "EI5b";
    }

    if (kind == "InputAction") {
        return "registered by the ScriptInput bridge";
    }

    if (kind == "CVarRef") {
        return "registered by the script session of ScriptWorld";
    }

    return "EI5g"; // Soft·하드 참조 에셋·Row·Class
}

// 등록되지 않은 host 언어 함수를 맡는 단계다(17장 21.2절 표).
const char* LanguageStage(StringView name) noexcept {
    if (name.StartsWith("Text.")) {
        return "EI5b";
    }

    if (name.StartsWith("InputAction.")) {
        return "registered by the ScriptInput bridge";
    }

    if (name.StartsWith("Saves.")) {
        return "registered by the ScriptSave bridge";
    }

    if (name.StartsWith("CVars.") || name.StartsWith("CVarRef.") || name.StartsWith("Settings.") ||
        name.StartsWith("Time.")) {
        return "registered by the script session of ScriptWorld";
    }

    return "EI5g"; // Assets·LoadRequest·Class
}

} // namespace

Result<void> ScriptHost::AddLiteralProvider(const ScriptLiteralProvider& provider) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptHostLiterals,
                   "Sparks literal provider '{Kind}' was not added: {Reason}", provider.kind, why);
        return Result<void>::Failure(error);
    };

    if (provider.kind.IsEmpty() || provider.bind == nullptr || provider.make == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the kind is empty or a function is null");
    }

    ScriptLiteralBind builtinBind = nullptr;
    ScriptLiteralMake builtinMake = nullptr;
    bool known = BuiltinLiteral(provider.kind, builtinBind, builtinMake);
    for (const LiteralProviderEntry& entry : literalProviders_) {
        known = known || entry.kind.View() == provider.kind;
    }

    if (known) {
        return refuse(ErrorCode::AlreadyExists, "a provider for this kind already exists");
    }

    if (literalProviders_.Size() >= MaxLiteralProviders) {
        return refuse(ErrorCode::CapacityExceeded, "the literal provider table is full");
    }

    LiteralProviderEntry entry(*allocator_);
    if (!entry.kind.TryAssign(provider.kind)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    entry.context = provider.context;
    entry.bind = provider.bind;
    entry.make = provider.make;
    return literalProviders_.TryPushBack(Move(entry));
}

Result<void> ScriptHost::AddLanguageFunction(const ScriptLanguageFunction& function) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptHostLiterals,
                   "Sparks host language function '{Function}' was not added: {Reason}",
                   function.name, why);
        return Result<void>::Failure(error);
    };

    if (function.name.IsEmpty() || function.bind == nullptr || function.call == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the name is empty or a function is null");
    }

    ScriptLanguageBind builtinBind = nullptr;
    ScriptLanguageCall builtinCall = nullptr;
    bool known = BuiltinLanguageFunction(function.name, builtinBind, builtinCall);
    for (const LanguageFunctionEntry& entry : languageFunctions_) {
        known = known || entry.name.View() == function.name;
    }

    if (known) {
        return refuse(ErrorCode::AlreadyExists, "a function with this name already exists");
    }

    if (languageFunctions_.Size() >= MaxLanguageFunctions) {
        return refuse(ErrorCode::CapacityExceeded, "the host language function table is full");
    }

    LanguageFunctionEntry entry(*allocator_);
    if (!entry.name.TryAssign(function.name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    entry.context = function.context;
    entry.bind = function.bind;
    entry.call = function.call;
    entry.access = function.access;
    return languageFunctions_.TryPushBack(Move(entry));
}

Result<void> ScriptHost::AddLanguageEvent(const ScriptLanguageEvent& event) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptHostLiterals, "Sparks language event '{Event}' was not added: {Reason}",
                   event.name, why);
        return Result<void>::Failure(error);
    };

    if (event.name.IsEmpty() || event.bind == nullptr || event.connect == nullptr ||
        event.disconnect == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the name is empty or a function is null");
    }

    for (const LanguageEventEntry& entry : languageEvents_) {
        if (entry.name.View() == event.name) {
            return refuse(ErrorCode::AlreadyExists, "an event with this name already exists");
        }
    }

    if (languageEvents_.Size() >= MaxLanguageEvents) {
        return refuse(ErrorCode::CapacityExceeded, "the language event table is full");
    }

    LanguageEventEntry entry(*allocator_);
    if (!entry.name.TryAssign(event.name)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    entry.context = event.context;
    entry.bind = event.bind;
    entry.connect = event.connect;
    entry.disconnect = event.disconnect;
    entry.access = event.access;
    return languageEvents_.TryPushBack(Move(entry));
}

ScriptAccess ScriptHost::LanguageFunctionAccess(StringView name) const noexcept {
    const StringView head = LiteralHead(name);
    ScriptLanguageBind bind = nullptr;
    ScriptLanguageCall call = nullptr;
    if (BuiltinLanguageFunction(head, bind, call)) {
        return ScriptAccess::World;
    }

    for (const LanguageFunctionEntry& entry : languageFunctions_) {
        if (entry.name.View() == head) {
            return entry.access;
        }
    }

    return ScriptAccess::Unspecified;
}

bool ScriptHost::LanguageEventAccess(StringView name, ScriptAccess& out) const noexcept {
    for (const LanguageEventEntry& entry : languageEvents_) {
        if (entry.name.View() == name) {
            out = entry.access;
            return true;
        }
    }

    return false;
}

Result<void> ScriptHost::AddHostValueKind(ScriptHostValueKind kind, ScriptHostValueQuery query,
                                          void* context, ScriptHostValueOps ops) noexcept {
    const auto refuse = [&](ErrorCode error, const char* why) noexcept {
        Log::Error(LogScriptHostLiterals, "Sparks host value kind {Kind} was not added: {Reason}",
                   static_cast<uint32>(kind), why);
        return Result<void>::Failure(error);
    };

    if (kind == ScriptHostValueKind::None || kind >= ScriptHostValueKind::Count ||
        query == nullptr) {
        return refuse(ErrorCode::InvalidArgument, "the kind is out of range or the query is null");
    }

    if ((ops.toId == nullptr) != (ops.fromId == nullptr)) {
        return refuse(ErrorCode::InvalidArgument, "the engine id conversion needs both directions");
    }

    HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    if (entry.query != nullptr) {
        return refuse(ErrorCode::AlreadyExists, "a query for this kind already exists");
    }

    entry.query = query;
    entry.context = context;
    entry.ops = ops;
    return Result<void>::Success();
}

Result<uint64> ScriptHost::BindRequestProgress(void*, StringView, StringView descriptor, TypeId,
                                               StringBuilderBase& reason) noexcept {
    // 수신자 요청 handle Ref 1, 결과 float Scalar 1이다.
    constexpr StringView Expected = "x>f64";
    if (descriptor != Expected) {
        reason.AppendFormat("descriptor '{}' does not match the host signature '{}'", descriptor,
                            Expected);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint64>::Success(0);
}

sparks::VmFaultKind ScriptHost::CallRequestProgress(void* context, uint64,
                                                    sparks::VmHostCall& call) noexcept {
    const ScriptHost& host = *static_cast<const ScriptHost*>(context);
    if (call.Refs().Size() < 1 || call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const uint64 request = call.Refs()[0];
    const ScriptHostValueKind kind = ScriptHostValueKindOf(request);
    double progress = 0.0;
    const HostValueKindEntry* const entry = kind != ScriptHostValueKind::None
                                                ? &host.hostValueKinds_[static_cast<usize>(kind)]
                                                : nullptr;
    if (entry == nullptr || entry->ops.progress == nullptr ||
        !entry->ops.progress(entry->context, ScriptHostValueIndexOf(request), progress)) {
        Log::Error(LogScriptHostLiterals,
                   "LoadRequest.Progress got a receiver ({Value}) that is not a live load request",
                   request);
        return sparks::VmFaultKind::ContractViolation;
    }

    call.Scalars()[0] = platform::BitCast<uint64>(progress);
    return sparks::VmFaultKind::None;
}

ScriptHostValueKind ScriptHost::HostValueKindOfType(TypeId type) const noexcept {
    for (usize kind = 1; kind < static_cast<usize>(ScriptHostValueKind::Count); ++kind) {
        const HostValueKindEntry& entry = hostValueKinds_[kind];
        if (entry.ops.claimsType != nullptr && entry.ops.claimsType(entry.context, type)) {
            return static_cast<ScriptHostValueKind>(kind);
        }
    }

    return ScriptHostValueKind::None;
}

Result<void> ScriptHost::HostValueToId(ScriptHostValueKind kind, uint64 value, StringView member,
                                       Guid& out) const noexcept {
    out = Guid{};
    if (value == 0) {
        return Result<void>::Success();
    }

    if (!IsScriptHostValue(value) || ScriptHostValueKindOf(value) != kind) {
        Log::Error(LogScriptHostLiterals,
                   "Sparks value of {Member} is not a host value of kind {Kind}; it has no "
                   "engine id",
                   member, static_cast<uint32>(kind));
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    if (entry.ops.toId == nullptr) {
        Log::Error(LogScriptHostLiterals,
                   "Sparks value of {Member} has no engine id: host value kind {Kind} has no id "
                   "conversion (install its bridge)",
                   member, static_cast<uint32>(kind));
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!entry.ops.toId(entry.context, ScriptHostValueIndexOf(value), out)) {
        Log::Error(LogScriptHostLiterals,
                   "Sparks value of {Member} is host value {Index} of kind {Kind}, which its "
                   "bridge does not know",
                   member, ScriptHostValueIndexOf(value), static_cast<uint32>(kind));
        out = Guid{};
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<uint64> ScriptHost::HostValueOfId(ScriptHostValueKind kind, const Guid& id,
                                         StringView member, TypeId target,
                                         bool required) const noexcept {
    if (id == Guid{}) {
        // `T?`가 아닌 자리의 VM 값은 null이 아니다(25장 29.7절 a2-D5).
        if (required) {
            Log::Error(LogScriptHostLiterals,
                       "Engine value for {Member} is empty, but the Sparks value is not optional",
                       member);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<uint64>::Success(0);
    }

    const HostValueKindEntry& entry = hostValueKinds_[static_cast<usize>(kind)];
    if (entry.ops.fromId == nullptr) {
        Log::Error(LogScriptHostLiterals,
                   "Engine id {Id} for {Member} cannot become a Sparks value: host value kind "
                   "{Kind} has no id conversion (install its bridge)",
                   id, member, static_cast<uint32>(kind));
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    uint64 index = 0;
    if (!entry.ops.fromId(entry.context, id, target, index)) {
        Log::Error(LogScriptHostLiterals,
                   "Engine id {Id} for {Member} was not taken by host value kind {Kind} (not in "
                   "its dictionary, or refused by its bridge)",
                   id, member, static_cast<uint32>(kind));
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint64>::Success(MakeScriptHostValue(kind, index));
}

bool IsHardAssetLiteral(StringView type, TypeId target) noexcept {
    return target != TypeId{} && LiteralHead(type) != "Soft";
}

Result<sparks::VmHostBinding> ScriptHost::BindLiteral(const sparks::VmBindRequest& request,
                                                      StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    const StringView kind = LiteralHead(request.name);
    Binding binding;
    binding.kind = request.kind;
    binding.name = request.name;
    ScriptLiteralBind bind = nullptr;
    if (BuiltinLiteral(kind, bind, binding.make)) {
        binding.provider = this;
    } else {
        for (const LiteralProviderEntry& entry : literalProviders_) {
            if (entry.kind.View() == kind) {
                bind = entry.bind;
                binding.make = entry.make;
                binding.provider = entry.context;
            }
        }
    }

    // 하드 에셋 리터럴은 대상 TypeId로 공급자를 찾는다(25장 29.32절 c4-D1 — 이름은 대상 타입
    // 표기라 종류마다 다르다).
    const TypeId target{request.id.high, request.id.low};
    if (bind == nullptr && IsHardAssetLiteral(request.name, target)) {
        for (const LiteralProviderEntry& entry : literalProviders_) {
            if (entry.kind.View() == ScriptHardAssetLiteralKind) {
                bind = entry.bind;
                binding.make = entry.make;
                binding.provider = entry.context;
            }
        }
    }

    if (bind == nullptr) {
        reason.AppendFormat("'{}': no literal provider for '{}' ({})", request.name, kind,
                            LiteralStage(kind, target));
        return Out::Failure(ErrorCode::Unsupported);
    }

    ScriptLiteralRequest literal;
    literal.type = request.name;
    literal.text = request.literal;
    literal.namedArguments = request.namedArguments;
    literal.target = target;
    StringBuilder<ProviderReasonBytes> why(*allocator_);
    auto bound = bind(binding.provider, literal, why);
    if (!bound) {
        if (bound.Error() != ErrorCode::OutOfMemory) {
            reason.AppendFormat("'{}': {}", request.name,
                                why.IsEmpty() ? StringView("rejected by the literal provider")
                                              : why.View());
        }

        return Out::Failure(bound.Error());
    }

    binding.providerValue = bound.Value().value;
    if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    // 배치는 VM 링크가 본다(bank 범위·Ref·Buf 1 slot — 어긋나면 링크 거부).
    sparks::VmHostBinding out;
    out.id = bindings_.Size() - 1;
    out.bank = bound.Value().bank;
    out.slots = bound.Value().slots;
    return Out::Success(out);
}

Result<sparks::VmHostBinding> ScriptHost::BindLanguageFunction(const sparks::VmBindRequest& request,
                                                               StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    const StringView name = LiteralHead(request.name);
    Binding binding;
    binding.kind = request.kind;
    binding.name = request.name;
    ScriptLanguageBind bind = nullptr;
    if (BuiltinLanguageFunction(name, bind, binding.language)) {
        binding.provider = this;
    } else {
        for (const LanguageFunctionEntry& entry : languageFunctions_) {
            if (entry.name.View() == name) {
                bind = entry.bind;
                binding.language = entry.call;
                binding.provider = entry.context;
            }
        }
    }

    if (bind == nullptr) {
        reason.AppendFormat("'{}': the host language function is not available yet ({})",
                            request.name, LanguageStage(name));
        return Out::Failure(ErrorCode::Unsupported);
    }

    StringBuilder<ProviderReasonBytes> why(*allocator_);
    // 첫 타입 인자의 안정 ID다(없으면 0 — 21장 25.12절 d5-D1).
    const TypeId typeArgument{request.typeArgumentId.high, request.typeArgumentId.low};
    auto bound = bind(binding.provider, request.name, request.descriptor, typeArgument, why);
    if (!bound) {
        if (bound.Error() != ErrorCode::OutOfMemory) {
            reason.AppendFormat("'{}': {}", request.name,
                                why.IsEmpty() ? StringView("rejected by the host") : why.View());
        }

        return Out::Failure(bound.Error());
    }

    binding.providerValue = bound.Value();
    if (auto pushed = bindings_.TryPushBack(Move(binding)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    sparks::VmHostBinding out;
    out.id = bindings_.Size() - 1;
    return Out::Success(out);
}

Result<sparks::VmHostBinding> ScriptHost::BindLanguageEvent(const sparks::VmBindRequest& request,
                                                            StringBuilderBase& reason) noexcept {
    using Out = Result<sparks::VmHostBinding>;
    usize provider = languageEvents_.Size();
    for (usize at = 0; at < languageEvents_.Size(); ++at) {
        provider = languageEvents_[at].name.View() == request.name ? at : provider;
    }

    if (provider == languageEvents_.Size()) {
        if (request.name.StartsWith("InputAction.") || request.name.StartsWith("CVars.")) {
            reason.AppendFormat("'{}': no language event provider for '{}' ({})", request.name,
                                request.name, LanguageStage(request.name));
            return Out::Failure(ErrorCode::Unsupported);
        }

        reason.AppendFormat("'{}': the engine event has no stable ID", request.name);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const LanguageEventEntry& entry = languageEvents_[provider];
    StringBuilder<ProviderReasonBytes> why(*allocator_);
    auto bound = entry.bind(entry.context, request.name, request.descriptor, why);
    if (!bound) {
        if (bound.Error() != ErrorCode::OutOfMemory) {
            reason.AppendFormat(
                "'{}': {}", request.name,
                why.IsEmpty() ? StringView("rejected by the language event provider") : why.View());
        }

        return Out::Failure(bound.Error());
    }

    // 같은 공급자·같은 값은 묶음 하나다(정규 key가 같다).
    uint64 id = 0;
    for (usize at = 0; at < eventBindings_.Size() && id == 0; ++at) {
        const EventBinding& known = *eventBindings_[at];
        if (known.language == provider + 1 && known.languageValue == bound.Value()) {
            id = at + 1;
        }
    }

    if (id == 0) {
        auto made = UniquePtr<EventBinding>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Out::Failure(made.Error());
        }

        EventBinding& binding = *made.Value();
        binding.language = static_cast<uint32>(provider + 1);
        binding.languageValue = bound.Value();
        if (!binding.name.TryAssign(request.name)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = eventBindings_.TryPushBack(Move(made.Value())); !pushed) {
            return Out::Failure(pushed.Error());
        }

        id = eventBindings_.Size();
    }

    sparks::VmHostBinding out;
    out.id = id;
    out.eventKey = EventKeyOf(*eventBindings_[id - 1]);
    return Out::Success(out);
}

} // namespace rocks
