#pragma once

#include <Core/Result.h>

namespace rocks {

class EffectCalculationContext;
class EffectDependency;

// MagnitudeCalculation의 실행 객체다(Docs/Design/Abilities 5.5절). 효과의 사본이 갖고, 사본을 쓰는
// 모든 대상이 함께 쓴다. 만든 뒤에는 바뀌지 않는다.
//
// 스레드: 대상 World의 게임 스레드에서 부른다.
class ROCKS_ABILITIES_API MagnitudeRuntimeCalculation {
public:
    MagnitudeRuntimeCalculation(const MagnitudeRuntimeCalculation&) = delete;
    MagnitudeRuntimeCalculation& operator=(const MagnitudeRuntimeCalculation&) = delete;
    virtual ~MagnitudeRuntimeCalculation();

    // 크기를 셈한다. 한 적용에서 여러 번, 수치를 세는 가운데도 부른다. 같은 것을 읽으면 같은 답을
    // 하고 아무것도 바꾸지 않는다. 여기서 수치나 효과를 바꾸려 하면 Busy다. 오류나 유한하지 않은
    // 값이면 적용을 거절하고, 이미 붙은 효과는 앞의 크기를 지킨다.
    virtual Result<float> Calculate(const EffectCalculationContext& context) const noexcept = 0;

    // 크기가 기대는 효과 밖의 것이다(UE GetExternalModifierDependencyMulticast). 효과가 붙을 때, 또
    // 적용되어 쌓일 때, 억제가 풀릴 때 묻는다. 붙은 효과의 레벨이나 넣은 크기만 고칠 때는 다시
    // 묻지 않는다. 그것이 바뀌었다고 알리면 Calculate를 다시 부른다. 고쳐 쓰지 않으면 없다. 잡은
    // 수치의 바뀜은 말하지 않아도 따라간다. 돌려준 것은 부른 동안만 살아 있으면 된다. Calculate와
    // 같이 아무것도 바꾸지 않는다.
    virtual EffectDependency* DependsOn(const EffectCalculationContext& context) const noexcept;

protected:
    MagnitudeRuntimeCalculation() noexcept = default;
};

} // namespace rocks
