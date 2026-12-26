#include "EnvQueryParamSource.h"

#include <Ai/Blackboard/BlackboardComponent.h>
#include <Ai/Eqs/EnvQueryRequest.h>

namespace rocks::eqs_param {

bool AcceptsKey(AiParamType type, BlackboardKeyKind kind) noexcept {
    switch (type) {
    case AiParamType::Float:
    case AiParamType::Int:
        return kind == BlackboardKeyKind::Float || kind == BlackboardKeyKind::Int;
    case AiParamType::Bool:
        return kind == BlackboardKeyKind::Bool;
    }

    return false;
}

EnvQueryParamValue ReadKey(const BlackboardComponent& blackboard, BlackboardKey key,
                           BlackboardKeyKind kind) noexcept {
    switch (kind) {
    case BlackboardKeyKind::Int:
        return EnvQueryParamValue::FromInt(blackboard.GetValueAsInt(key));
    case BlackboardKeyKind::Bool:
        return EnvQueryParamValue::FromBool(blackboard.GetValueAsBool(key));
    default:
        break;
    }

    return EnvQueryParamValue::FromFloat(blackboard.GetValueAsFloat(key));
}

Result<void> Set(EnvQueryRequest& request, Name name, AiParamType type,
                 EnvQueryParamValue value) noexcept {
    switch (type) {
    case AiParamType::Float:
        return request.SetFloatParam(name, value.AsFloat());
    case AiParamType::Int:
        return request.SetIntParam(name, value.AsInt());
    case AiParamType::Bool:
        return request.SetBoolParam(name, value.AsBool());
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::eqs_param
