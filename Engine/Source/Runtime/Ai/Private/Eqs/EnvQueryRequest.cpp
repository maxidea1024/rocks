#include "../AiLog.h"

#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Core/Move.h>
#include <World/World.h>

// 질의 실행 요청이다(UE FEnvQueryRequest — Docs/Design/AiRuntime 11.9절).
namespace rocks {

Result<void> EnvQueryRequest::SetParam(Name name, EnvQueryParamValue value) noexcept {
    for (NamedParam& param : params_) {
        if (param.name == name) {
            param.value = value;
            return Result<void>::Success();
        }
    }

    return params_.TryPushBack(NamedParam{name, value});
}

Result<void> EnvQueryRequest::SetFloatParam(Name name, float value) noexcept {
    return SetParam(name, EnvQueryParamValue::FromFloat(value));
}

Result<void> EnvQueryRequest::SetIntParam(Name name, int32 value) noexcept {
    return SetParam(name, EnvQueryParamValue::FromInt(value));
}

Result<void> EnvQueryRequest::SetBoolParam(Name name, bool value) noexcept {
    return SetParam(name, EnvQueryParamValue::FromBool(value));
}

Result<void> EnvQueryRequest::SetNamedParam(const EnvNamedValue& param) noexcept {
    switch (param.paramType) {
    case AiParamType::Int:
        return SetIntParam(param.paramName, static_cast<int32>(param.value));
    case AiParamType::Bool:
        return SetBoolParam(param.paramName, param.value > 0.0f);
    case AiParamType::Float:
        break;
    }

    return SetFloatParam(param.paramName, param.value);
}

Result<void> EnvQueryRequest::SetNamedParams(Span<const EnvNamedValue> params) noexcept {
    for (const EnvNamedValue& param : params) {
        if (auto set = SetNamedParam(param); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

int32 EnvQueryRequest::Execute(World& world, EnvQueryRunMode mode,
                               EnvQueryFinishedDelegate finished) const noexcept {
    const StringView queryName = query_ ? query_->Name() : StringView("None");
    if (owner_.IsNull()) {
        Log::Warning(LogEqs, "Unknown owner of request: {Query}", queryName);
        return EnvQueryInvalidId;
    }

    auto* manager = world.GetSubsystem<EnvQueryManager>();
    if (manager == nullptr) {
        Log::Warning(LogEqs, "Missing EQS manager!");
        return EnvQueryInvalidId;
    }

    return manager->RunQuery(*this, mode, Move(finished));
}

} // namespace rocks
