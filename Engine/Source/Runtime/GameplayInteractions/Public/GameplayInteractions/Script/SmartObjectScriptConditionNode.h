#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <GameplayInteractions/Script/SmartObjectScriptCondition.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>
#include <WorldConditions/WorldCondition.h>

namespace rocks {

// Sparks 클래스로 답하는 선택 조건이다(Docs/Design/SmartObject 7.2절). 답을 캐시하지 않는다. 문맥
// data SmartObjectHandle을 가진 스키마(SmartObjectConditionSchema)에서만 쓴다.
//
// 사용 예:
//   node->scriptClass = ClassRef<SmartObjectScriptCondition>(isOpenAtNightClassId);
//   node->inputs.AddProperties(types, allocator, descs);   // 이름은 스크립트 필드와 같게
ROCKS_CLASS(DisplayName = "Script Condition", Category = "Smart Object")
class ROCKS_GAMEPLAYINTERACTIONS_API SmartObjectScriptConditionNode final : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectScriptConditionNode(Allocator& allocator) noexcept
        : WorldCondition(allocator) {
    }

    // 오류(Error 로그 뒤): 클래스가 비었거나 기반 자신이면 InvalidArgument, 등록된 클래스가 기반의
    // 파생이 아니면 TypeMismatch, inputs의 이름이나 형식이 그 필드와 맞지 않으면 그 사유, 할당
    // 실패. 등록되지 않은 클래스는 식을 활성화할 때 확인한다.
    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    // 답을 정하는 Sparks 클래스다.
    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<SmartObjectScriptCondition> scriptClass;
    // 객체를 만들 때 같은 이름의 필드에 쓰는 값이다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag inputs;
};

} // namespace rocks
