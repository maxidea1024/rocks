#pragma once

#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름 있는 질의 매개변수 하나다(UE FEnvNamedValue — Docs/Design/AiRuntime 11.2절). EnvQuery::
// CollectQueryParams가 모으고 질의 요청 SetNamedParam이 받는다.
//
// 사용 예:
//   EnvNamedValue param;
//   param.paramName = radiusName;
//   param.paramType = AiParamType::Float;
//   param.value = 600.0f;
//   request.SetNamedParam(param);
ROCKS_STRUCT()
struct ROCKS_AI_API EnvNamedValue {
    ROCKS_GENERATED_BODY()

    // 매개변수 이름이다(UE ParamName).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Parameter name.")
    Name paramName;
    // 값의 형식이다(UE ParamType).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Parameter type.")
    AiParamType paramType = AiParamType::Float;
    // 값이다(UE Value — Int는 정수 값, Bool은 0보다 크면 참).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Parameter value.")
    float value = 0.0f;
};

} // namespace rocks
