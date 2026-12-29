#pragma once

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

} // namespace rocks::material::detail
