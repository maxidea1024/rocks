#pragma once

#include <Abilities/EffectCondition.h>
#include <Abilities/Script/EffectConditionScript.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스가 정하는 조건이다(Docs/Design/Abilities 9.7절). EffectCustomCondition의
// conditions에 넣는다.
//
// 사용 예(에셋): scriptClass = OnlyWeak, values = {Limit: 2}.
ROCKS_CLASS(DisplayName = "Script Condition")
class ROCKS_ABILITIES_API ScriptEffectCondition final : public EffectCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptEffectCondition(Allocator& allocator) noexcept;
    ~ScriptEffectCondition() noexcept;

    Result<UniquePtr<EffectRuntimeCondition>>
    CreateRuntimeCondition(EffectDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<EffectConditionScript> scriptClass;
    // 같은 이름의 필드에 첫 함수를 부르기 전에 쓴다. 객체 참조는 담지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag values;
};

} // namespace rocks
