#pragma once

#include <Abilities/AttributeKey.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>

namespace rocks {

class AttributeSet;
class NamePool;
class TypeRegistry;

// 에셋과 컴포넌트에 적는 수치다(Docs/Design/Abilities 2.1절). 묶음 클래스와 필드 이름으로 적고,
// 실행할 때 AttributeKey로 푼다.
ROCKS_STRUCT(ScriptType)
struct ROCKS_ABILITIES_API AttributeRef {
    ROCKS_GENERATED_BODY()

    // 수치가 든 묶음 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") ClassRef<AttributeSet> set;
    // 그 묶음의 필드 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Attribute") Name attribute;

    bool IsNull() const noexcept {
        return set.IsNull();
    }

    // 실행에 쓰는 값으로 푼다. 오류: 묶음이 비었거나 AttributeSet이 아니면 InvalidArgument,
    // 등록되지 않은 묶음이거나 그런 수치가 없으면 NotFound, 다른 pool의 이름이면 StaleHandle.
    //
    // 사용 예:
    //   auto key = ref.Resolve(registry.Types(), names);
    //   if (!key) { return Result<void>::Failure(key.Error()); }
    Result<AttributeKey> Resolve(TypeRegistry& types, NamePool& names) const noexcept;
};

} // namespace rocks
