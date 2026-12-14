#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>

namespace rocks {

// 형식 있는 질의 매개변수 값이다(UE FEnvQueryRequest::NamedParams의 float 칸 —
// Docs/Design/AiRuntime 11.9절, AID68). UE는 int를 float bit로 숨기지만 Rocks는 형식을 지키고, 다른
// 형식으로 읽으면 바꿔 읽는다: int → float 그대로, float → int 0쪽 버림, bool → float ±1·int 1/0,
// float·int → bool 0보다 큼·0이 아님.
//
// 사용 예:
//   const EnvQueryParamValue radius = EnvQueryParamValue::FromFloat(750.0f);
//   const float value = radius.AsFloat();
struct EnvQueryParamValue {
    static constexpr EnvQueryParamValue FromFloat(float value) noexcept {
        EnvQueryParamValue result;
        result.type = AiParamType::Float;
        result.floatValue = value;
        return result;
    }

    static constexpr EnvQueryParamValue FromInt(int32 value) noexcept {
        EnvQueryParamValue result;
        result.type = AiParamType::Int;
        result.intValue = value;
        return result;
    }

    static constexpr EnvQueryParamValue FromBool(bool value) noexcept {
        EnvQueryParamValue result;
        result.type = AiParamType::Bool;
        result.boolValue = value;
        return result;
    }

    constexpr float AsFloat() const noexcept {
        switch (type) {
        case AiParamType::Int:
            return static_cast<float>(intValue);
        case AiParamType::Bool:
            return boolValue ? 1.0f : -1.0f;
        case AiParamType::Float:
            break;
        }

        return floatValue;
    }

    constexpr int32 AsInt() const noexcept {
        switch (type) {
        case AiParamType::Float:
            return static_cast<int32>(floatValue);
        case AiParamType::Bool:
            return boolValue ? 1 : 0;
        case AiParamType::Int:
            break;
        }

        return intValue;
    }

    constexpr bool AsBool() const noexcept {
        switch (type) {
        case AiParamType::Float:
            return floatValue > 0.0f;
        case AiParamType::Int:
            return intValue != 0;
        case AiParamType::Bool:
            break;
        }

        return boolValue;
    }

    AiParamType type = AiParamType::Float;
    float floatValue = 0.0f;
    int32 intValue = 0;
    bool boolValue = false;
};

} // namespace rocks
