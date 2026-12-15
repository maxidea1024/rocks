#pragma once

#include <Ai/Blackboard/BlackboardKeySelector.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 질의 실행 노드가 넘기는 이름 있는 매개변수 하나다(UE FAIDynamicParam — Docs/Design/AiRuntime
// 13.2절). 값은 정적 값이거나 blackboard key에서 읽는다. CollectEnvQueryParams가 질의 에셋에서 모아
// 노드의 queryConfig를 맞추고, PrepareEnvQueryRequest가 key를 풀어 실행 요청을 만든다.
//
// 사용 예:
//   AiDynamicParam param(allocator);
//   param.paramName = radiusName;
//   param.paramType = AiParamType::Float;
//   param.value = 600.0f;
//   (void)param.ConfigureBlackboardKey();
//   param.blackboardKey.selectedKeyName = radiusKeyName;   // 값 대신 blackboard에서 읽는다
//
// 주의: key 선택자의 허용 종류(filter)는 저장되지 않는 실행 값이다. 다시 읽은 매개변수는 쓰기 전에
// ConfigureBlackboardKey를 불러야 한다(13.2절).
ROCKS_STRUCT()
struct ROCKS_AI_API AiDynamicParam {
    ROCKS_GENERATED_BODY()

    explicit AiDynamicParam(Allocator& allocator) noexcept : blackboardKey(allocator) {
        blackboardKey.AllowNoneAsValue(true);
    }

    // key 선택자의 filter를 형식대로 다시 넣는다(UE ConfigureBBKey) — Float·Int는 Float·Int key,
    // Bool은 Bool key다. None을 허용한다. 오류: 할당 실패(filter는 비어 있을 수 있다).
    Result<void> ConfigureBlackboardKey() noexcept;

    // 매개변수 이름이다(UE ParamName — 질의 data provider의 QueryParams 이름).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Query parameter name.")
    Name paramName;
    // 값의 형식이다(UE ParamType).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Query parameter type.")
    AiParamType paramType = AiParamType::Float;
    // blackboard key로 값을 줄 수 있는지다(UE bAllowBBKey).
    ROCKS_PROPERTY(Edit, Category = "Param",
                   Help = "Allow reading the value from a blackboard key.")
    bool allowBlackboardKey = true;
    // 정적 값이다(UE Value — Int는 정수 값, Bool은 0보다 크면 참).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Value used when no blackboard key is set.")
    float value = 0.0f;
    // 값을 읽을 blackboard key다(UE BBKey — None 허용).
    ROCKS_PROPERTY(Edit, Category = "Param", Help = "Blackboard key that provides the value.")
    BlackboardKeySelector blackboardKey;
};

} // namespace rocks
