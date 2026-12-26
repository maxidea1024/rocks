#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 수학 노드의 값 계산이다(Docs/Design/MaterialSystem 6.8절 — UE FHLSLMaterialTranslator의 같은 이름
// 함수). 엔진 노드와 공개 lowering 문맥(MaterialLoweringContext)이 함께 쓴다. 피연산자가
// NoIrValue면 진단 없이 NoIrValue다.
namespace rocks::material::detail {

class LoweringContext;

// Clamp 피연산자마다의 진단 위치다(빈 문자열이면 노드 전체).
struct ClampPins {
    StringView value;
    StringView low;
    StringView high;
};

// 결과는 value 타입이고 low·high를 그 타입으로 맞춘다. 상수 0·1이면 saturate다.
Result<IrValueId> ClampValue(LoweringContext& context, IrValueId value, IrValueId low,
                             IrValueId high, const ClampPins& pins) noexcept;

// a와 b가 같거나 alpha가 상수 0·1이면 식 없이 그 값이다.
Result<IrValueId> LerpValue(LoweringContext& context, IrValueId a, IrValueId b,
                            IrValueId alpha) noexcept;

// 스칼라는 넓은 쪽으로 복제한다. 폭이 다른 두 벡터는 V1이다.
Result<IrValueId> DotValue(LoweringContext& context, IrValueId a, IrValueId b) noexcept;

// 성분을 잇는다(합 ≤ 4). 한쪽이 Double이면 Double, 아니면 Float다.
Result<IrValueId> AppendValue(LoweringContext& context, IrValueId a, IrValueId b) noexcept;

} // namespace rocks::material::detail
