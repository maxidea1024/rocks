#pragma once

#include <Ai/DataProviders/AiDataProvider.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 질의 실행 매개변수를 읽는 provider다(UE UAIDataProvider_QueryParams — Docs/Design/AiRuntime
// 11.3절). 값은 EnvQueryManager가 그 질의에 둔 이름 있는 매개변수이고, 질의 밖이거나 manager가
// 없으면 0이다.
//
// 사용 예:
//   AiDataProviderQueryParams params;
//   params.paramName = names.Acquire("Radius").Value();
//   (void)value.binding.Emplace<AiDataProviderQueryParams>(types, allocator);
ROCKS_STRUCT()
struct ROCKS_AI_API AiDataProviderQueryParams : public AiDataProvider {
    ROCKS_GENERATED_BODY()

    // 바깥(behavior tree 노드 등)에 보이는 매개변수 이름이다(UE ParamName).
    ROCKS_PROPERTY(Edit, Category = "Provider",
                   Help = "Name this query parameter is exposed as to query runners.")
    Name paramName;
};

} // namespace rocks
