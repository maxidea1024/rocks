#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <WorldConditions/WorldConditionContextType.h>

namespace rocks {

// 문맥 data 하나의 서술이다(UE FWorldConditionContextDataDesc). 스키마의 ContextDataDescs가 준다.
//
// 사용 예:
//   static const WorldConditionDataDesc Descs[] = {
//       {"UserActor", TypeIdOf<Actor>(), WorldConditionContextType::Dynamic}};
struct WorldConditionDataDesc {
    // 식 안에서 겹치지 않는 이름이다. 비면 안 된다.
    StringView name;
    // 등록된 클래스나 struct다. 클래스면 파생 객체도 받는다.
    TypeId type;
    WorldConditionContextType contextType = WorldConditionContextType::Dynamic;
};

} // namespace rocks
