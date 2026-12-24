#pragma once

#include <Abilities/AbilityTargetSelf.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <World/Actor.h>

namespace rocks {

// 대상에서 남길 Actor를 정한다(UE FGameplayTargetDataFilter — Docs/Design/Abilities 7.3절).
//
// 사용 예(폭발에 맞은 적마다 한 번):
//   AbilityTargetFilter filter;
//   filter.self = AbilityTargetSelf::ExceptSelf;
//   filter.requiredClass = ClassRef<Actor>::Of<Monster>();
//   filter.unique = true;
ROCKS_STRUCT(ScriptType)
struct AbilityTargetFilter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Filter")
    AbilityTargetSelf self = AbilityTargetSelf::Any;
    // 이 클래스와 파생 클래스만 남긴다. 비면 가리지 않는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Filter") ClassRef<Actor> requiredClass;
    // 위의 둘에 맞는 것을 빼고 맞지 않는 것을 남긴다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Filter") bool reversed = false;
    // 되풀이된 Actor를 뺀다. 먼저 나온 것이 남는다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Filter") bool unique = false;
};

} // namespace rocks
