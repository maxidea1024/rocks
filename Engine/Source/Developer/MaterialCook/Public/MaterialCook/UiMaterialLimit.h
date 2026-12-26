#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialArtifact.h>

namespace rocks {

// UI 렌더러가 머티리얼을 그리지 못하는 까닭이다(Docs/Design/UiToolkit 41.11절).
enum class UiMaterialLimit : uint8 {
    None,
    // 파라미터 컬렉션을 읽는다.
    ParameterCollection,
    // 2D가 아닌 텍스처를 읽는다(cube, volume, array, sparse volume).
    TextureKind
};

// artifact를 UI에 그리지 못하는 까닭이다. 그릴 수 있으면 None이다. 에디터의 미리보기가 그리기 전에
// 까닭을 보이는 데 쓴다.
//
// 사용 예:
//   if (FindUiMaterialLimit(material.artifacts[0]) == UiMaterialLimit::TextureKind) { ... }
ROCKS_MATERIALCOOK_API UiMaterialLimit
FindUiMaterialLimit(const material::MaterialArtifact& artifact) noexcept;

} // namespace rocks
