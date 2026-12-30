#pragma once

#include <Ai/Blackboard/BlackboardKeyType.h>
#include <Ai/Blackboard/BlackboardTypes.h>
#include <Ai/Eqs/EnvQueryParamValue.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class BlackboardComponent;
class EnvQueryRequest;

} // namespace rocks

// 질의 매개변수의 값을 정적 값이나 blackboard key에서 얻어 요청에 넣는다(Docs/Design/AiRuntime
// 13.2절). behavior tree의 요청과 EQS 시험용 Pawn이 함께 쓴다.
namespace rocks::eqs_param {

// 형식이 type인 매개변수가 kind 종류의 key를 받는지다(UE ConfigureBBKey의 filter와 같다).
bool AcceptsKey(AiParamType type, BlackboardKeyKind kind) noexcept;

// key의 값이다. kind는 AcceptsKey를 지난 key의 종류다.
EnvQueryParamValue ReadKey(const BlackboardComponent& blackboard, BlackboardKey key,
                           BlackboardKeyKind kind) noexcept;

// 값을 type으로 바꿔 넣는다. 오류: 할당 실패.
Result<void> Set(EnvQueryRequest& request, Name name, AiParamType type,
                 EnvQueryParamValue value) noexcept;

} // namespace rocks::eqs_param
