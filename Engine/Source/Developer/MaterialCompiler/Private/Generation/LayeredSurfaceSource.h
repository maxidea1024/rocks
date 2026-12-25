#pragma once

#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialIrLayeredSurface.h>

// closure 여럿으로 내보낸 표면의 생성 원문 가운데 IR 값이 없는 부분이다(Docs/Design/LayeredSurface
// 8.9절): 크기 정의와 연산 트리 함수.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   AppendLayeredSurfaceDefines(text, module.LayeredSurface());
//   if (auto status = text.Status(); !status) { return status; }
namespace rocks::material::detail {

// MATERIAL_LAYERED_* 정의를 더한다.
void AppendLayeredSurfaceDefines(StringBuilder<>& out, const IrLayeredSurface& layered) noexcept;

// CombineMaterialLayeredClosures 함수를 더한다(Layered/LayeredOperators.rsh의 함수를 부른다).
void AppendLayeredCombineFunction(StringBuilder<>& out, const IrLayeredSurface& layered) noexcept;

} // namespace rocks::material::detail
