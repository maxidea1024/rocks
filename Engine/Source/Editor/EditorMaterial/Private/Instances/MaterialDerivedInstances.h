#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

struct MaterialPlatformSubject;

// material 아래에서 셰이더를 따로 갖는 인스턴스를 out 뒤에 더한다(Docs/Design/MaterialEditor
// 15.5b절 — UE FMaterialEditor::RefreshStatsMaterials). 손자까지 가까운 것부터 이름 순이다. 그런
// 인스턴스의 아래는 보지 않는다. 열린 인스턴스는 저장하지 않은 값을 보고, 닫힌 인스턴스는 색인의
// 태그로 가리므로 열지 않는다. limit개에서 멈춘다. 오류: 할당 실패.
//
// 사용 예:
//   Array<MaterialPlatformSubject> found(allocator);
//   if (ListMaterialDerivedInstances(packages, index, material, 32, found)) { ... }
Result<void> ListMaterialDerivedInstances(EditorPackageSet& packages, const AssetIndex& index,
                                          AssetId material, usize limit,
                                          Array<MaterialPlatformSubject>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
