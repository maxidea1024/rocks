#pragma once

#include <Abilities/MagnitudeCalculation.h>
#include <Abilities/Script/EffectMagnitudeScript.h>
#include <Abilities/Script/EffectScriptCapture.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>

namespace rocks {

// Sparks 클래스가 셈하는 크기다(Docs/Design/Abilities 9.7절). CalculatedMagnitude의 calculation에
// 넣는다.
//
// 사용 예(에셋): scriptClass = Desperate, values = {Full: 200}, captures = [{Health, 원본의 체력}].
ROCKS_CLASS(DisplayName = "Script Calculation")
class ROCKS_ABILITIES_API ScriptMagnitudeCalculation final : public MagnitudeCalculation {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptMagnitudeCalculation(Allocator& allocator) noexcept;
    ~ScriptMagnitudeCalculation() noexcept;

    Result<UniquePtr<MagnitudeRuntimeCalculation>>
    CreateRuntimeCalculation(EffectDataReader& reader) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Script") ClassRef<EffectMagnitudeScript> scriptClass;
    // 같은 이름의 필드에 첫 함수를 부르기 전에 쓴다. 객체 참조는 담지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Script") PropertyBag values;
    // 스크립트가 이름으로 읽을 수치다.
    ROCKS_PROPERTY(Edit, Category = "Script") Array<EffectScriptCapture> captures;
};

} // namespace rocks
