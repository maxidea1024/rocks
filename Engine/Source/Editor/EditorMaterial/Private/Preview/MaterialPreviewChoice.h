#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EditorMaterial/MaterialEditorSettings.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 미리보기가 보일 도형이다(Docs/Design/MaterialEditor 6.2절 MED16). mesh는 shape가 Mesh일 때만
// 쓴다.
struct MaterialPreviewChoice {
    MaterialPreviewShape shape = MaterialPreviewShape::Sphere;
    AssetId mesh{};

    bool operator==(const MaterialPreviewChoice& other) const noexcept {
        return shape == other.shape && mesh == other.mesh;
    }
};

// 도형 하나의 글·아이콘·엔진 메시다.
struct MaterialPreviewShapeInfo {
    MaterialPreviewShape shape;
    TextLiteral label;
    ui::VectorImageKey icon;
    // `/Engine/BasicShapes`의 메시다. Mesh는 비어 있다.
    StringView path;
};

// 도형을 메뉴 순서로 준다. 마지막은 Mesh다.
Span<const MaterialPreviewShapeInfo> MaterialPreviewShapes() noexcept;
const MaterialPreviewShapeInfo& MaterialPreviewShapeInfoOf(MaterialPreviewShape shape) noexcept;

// 처음 보일 도형이다: 머티리얼의 preview.mesh(materialMesh), 없으면 사용자 설정이다.
MaterialPreviewChoice InitialMaterialPreviewChoice(AssetId materialMesh,
                                                   const MaterialEditorSettings& settings) noexcept;

} // namespace rocks::editor
