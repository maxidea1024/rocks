#pragma once

#include <Ai/Eqs/AiDynamicParam.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class EnvQuery;

// behavior tree 노드가 돌릴 질의와 매개변수다(UE FEQSParametrizedQueryExecutionRequest —
// Docs/Design/AiRuntime 13.3절). 노드 에셋 필드이고, 노드 template 만들기가
// PrepareEnvQueryRequest로 실행 값(EnvQueryPreparedRequest)을 만든다. 질의 참조는 Hard다(다른
// 패키지면 의존).
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Category = "EQS") EnvQueryParametrizedRequest eqsRequest;
//   // 편집기: 질의를 바꾸면 CollectEnvQueryParams(assets, access, query, eqsRequest.queryConfig)
ROCKS_STRUCT()
struct ROCKS_AI_API EnvQueryParametrizedRequest {
    ROCKS_GENERATED_BODY()

    explicit EnvQueryParametrizedRequest(Allocator& allocator) noexcept : queryConfig(allocator) {
    }

    // 돌릴 질의 에셋이다(UE QueryTemplate — 없으면 노드가 실행 때 실패한다).
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Query asset to run.")
    ObjectRef<EnvQuery> queryTemplate;
    // 질의 매개변수다(UE QueryConfig — CollectEnvQueryParams가 맞춘다).
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "Query parameters.")
    Array<AiDynamicParam> queryConfig;
    // 결과 고르기 방식이다(UE RunMode — 노드는 0번 item을 쓴다).
    ROCKS_PROPERTY(Edit, Category = "EQS", Help = "How the query picks its result.")
    EnvQueryRunMode runMode = EnvQueryRunMode::SingleResult;
};

} // namespace rocks
