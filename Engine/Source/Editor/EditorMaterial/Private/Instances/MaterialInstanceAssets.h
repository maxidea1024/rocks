#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Material/MaterialRootSubstitute.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

// asset 객체가 든 패키지의 id다. null이면 null id다. 오류: 객체를 찾지 못함, 열린 패키지가 아니면
// NotFound.
Result<AssetId> MaterialAssetIdOf(EditorPackageSet& packages, ObjectHandle asset) noexcept;

// id의 에셋 객체다(닫혀 있으면 패키지를 연다). null id면 null이다. 오류: 패키지를 열지 못함.
Result<ObjectHandle> OpenMaterialAsset(EditorPackageSet& packages, AssetId id) noexcept;

// material(Material이나 MaterialInstance) 사슬의 루트에 적용하지 않은 편집이 있으면 그 루트와
// 적용한 판이다(Docs/Design/MaterialEditor 15.1절 MED118). 아니거나 사슬이 끊겼거나 applied가
// null이면 비어 있다. 오류: 적용한 판을 열지 못함.
Result<MaterialRootSubstitute> FindAppliedMaterialRoot(EditorPackageSet& packages,
                                                       AppliedAssetReader* applied,
                                                       ObjectHandle material) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
