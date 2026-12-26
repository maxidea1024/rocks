#pragma once

#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialLoweringEntry.h>
#include <MaterialCompiler/MaterialOutputCheck.h>

namespace rocks::material {

// 노드 묶음 하나의 lowering 테이블이다(Docs/Design/Terrain 14.6.1절). 모듈이 노드 정의와 함께
// RegisterMaterialNodes로 등록한다.
//
// 사용 예:
//   Result<void> LowerDouble(MaterialLoweringContext& context) noexcept {
//       auto value = context.Input("Input");
//       if (!value) {
//           return Result<void>::Failure(value.Error());
//       }
//
//       auto doubled = context.Add(value.Value(), value.Value());
//       return doubled ? context.Output("Result", doubled.Value())
//                      : Result<void>::Failure(doubled.Error());
//   }
//
//   constexpr MaterialLoweringEntry MyEntries[] = {{"MyModule.Double", &LowerDouble}};
//   constexpr MaterialLoweringTable MyLowerings{MyEntries};
//
// 수명: 배열과 이름은 등록한 모듈의 정적 data다.
struct MaterialLoweringTable {
    Span<const MaterialLoweringEntry> entries;
    // 사용자 출력 노드의 속성 검사다(필요한 종류만).
    Span<const MaterialOutputCheck> outputChecks = {};
};

} // namespace rocks::material
