#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>

namespace rocks::editor {

struct MaterialInstanceRow;
struct MaterialParameterAssignment;

// scope 자리에서 덮은 값을 그 함수의 인스턴스가 덮을 값으로 바꿔 out 뒤에 붙인다(레이어의 Save
// Child — Docs/Design/MaterialEditor 15.8절). 레이어의 키는 레이어 id와 레이어 안의 호출 경로를
// 가지고, 함수 인스턴스의 키는 함수 안의 호출 경로만 가진다. static 값은 호출을 가리지 않으므로
// 경로도 버린다. 함수 인스턴스가 담지 못하는 종류(DynamicBool)는 뺀다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialParameterAssignment> values(allocator);
//   if (auto read = CollectMaterialLayerChildValues(editing.Rows(), scope, values)) { ... }
Result<void> CollectMaterialLayerChildValues(Span<const MaterialInstanceRow> rows,
                                             const MaterialLayerScope& scope,
                                             Array<MaterialParameterAssignment>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
