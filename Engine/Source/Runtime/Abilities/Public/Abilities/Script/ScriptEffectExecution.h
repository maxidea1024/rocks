#pragma once

#include <Abilities/EffectExecution.h>
#include <Abilities/Script/EffectExecutionScript.h>
#include <Abilities/Script/EffectScriptCapture.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스가 하는 실행 계산이다(Docs/Design/Abilities 9.7절). EffectExecutionEntry의
// execution에 넣는다.
//
// 사용 예(에셋): scriptClass = Strike, captures = [{Power, 원본의 공격력}, {Armor, 대상의 방어력},
// {Health, 대상의 체력}].
ROCKS_CLASS(DisplayName = "Script Execution")
class ROCKS_ABILITIES_API ScriptEffectExecution final : public EffectExecution {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptEffectExecution(Allocator& allocator) noexcept;
    ~ScriptEffectExecution() noexcept;

    Result<UniquePtr<EffectRuntimeExecution>>
    CreateRuntimeExecution(EffectDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<EffectExecutionScript> scriptClass;
    // 같은 이름의 필드에 첫 함수를 부르기 전에 쓴다. 객체 참조는 담지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag values;
    // 스크립트가 이름으로 읽을 수치다.
    ROCKS_PROPERTY(Edit, Category = "Script") Array<EffectScriptCapture> captures;
};

} // namespace rocks
