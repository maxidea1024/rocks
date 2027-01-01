#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialCompiler/MaterialIrValue.h>

// 텍스처를 읽는 노드들이 함께 쓰는 입력 맞춤이다(Docs/Design/MaterialSystem 6.10절 — 구현은
// LowerTextures.cpp).
namespace rocks::material::detail {

class LoweringContext;

// value를 Float width 폭으로 맞춘다(UE ForceCast — 스칼라 복제, 짧으면 0, 길면 앞). coordinate면
// Double을 addressModes(축마다 IrAddressModeBits)로 접어 낮추고 정수도 받는다. 아니면
// Float·Double만 받고 Double은 그냥 낮춘다. 맞지 않는 형은 pin 위치에 invalid로 진단하고
// NoIrValue다.
Result<IrValueId> FitFloat(LoweringContext& context, IrValueId value, uint8 width,
                           uint32 addressModes, StringView pin, StringView invalid,
                           bool coordinate) noexcept;

// 글꼴 페이지 텍스처를 읽은 색(Float4)이다(6.15절 4항). 좌표는 TexCoord 0, 샘플러는 텍스처의 것이고
// mip은 자동이며 view mip bias를 쓰지 않는다. isParameter면 이 노드의 파라미터 텍스처이고 page가 그
// 기본값이다(부르는 쪽이 FunctionOverride(Font)를 이미 찾아 page에 반영했다). 읽을 수 없는 텍스처면
// 진단하고 NoIrValue다.
Result<IrValueId> SampleFontPage(LoweringContext& context, Guid page, bool isParameter) noexcept;

// 색 value(Float4)를 출력 Result(RGB)·R·G·B·A로 낸다(커브 atlas 행과 글꼴 노드의 출력).
Result<void> EmitResultOutputs(LoweringContext& context, IrValueId value) noexcept;

} // namespace rocks::material::detail
