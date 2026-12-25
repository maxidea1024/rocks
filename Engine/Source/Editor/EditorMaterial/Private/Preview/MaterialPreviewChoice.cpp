#include "MaterialPreviewChoice.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr MaterialPreviewShapeInfo MaterialPreviewShapeRows[] = {
    {MaterialPreviewShape::Sphere, Loc("MaterialEditor.Preview.Sphere", "Sphere"),
     ui::VectorImageKey::FromPath("ClassIcons/Sphere"), "/Engine/BasicShapes/Sphere"},
    {MaterialPreviewShape::Cylinder, Loc("MaterialEditor.Preview.Cylinder", "Cylinder"),
     ui::VectorImageKey::FromPath("ClassIcons/Cylinder"), "/Engine/BasicShapes/Cylinder"},
    {MaterialPreviewShape::Plane, Loc("MaterialEditor.Preview.Plane", "Plane"),
     ui::VectorImageKey::FromPath("ClassIcons/Plane"), "/Engine/BasicShapes/Plane"},
    {MaterialPreviewShape::Cube, Loc("MaterialEditor.Preview.Cube", "Cube"),
     ui::VectorImageKey::FromPath("ClassIcons/Cube"), "/Engine/BasicShapes/Cube"},
    {MaterialPreviewShape::ShaderBall,
     Loc("MaterialEditor.Preview.ShaderBall", "Shader Ball",
         {.note = "A preview mesh made to judge materials: a ball on a stand."}),
     ui::VectorImageKey::FromPath("ClassIcons/ShaderBall"), "/Engine/Editor/Preview/ShaderBall"},
    {MaterialPreviewShape::Mesh,
     Loc("MaterialEditor.Preview.StaticMesh", "Static Mesh"),
     ui::VectorImageKey::FromPath("AssetBrowser/StaticMesh"),
     {}},
};

} // namespace

Span<const MaterialPreviewShapeInfo> MaterialPreviewShapes() noexcept {
    return Span<const MaterialPreviewShapeInfo>(MaterialPreviewShapeRows);
}

const MaterialPreviewShapeInfo& MaterialPreviewShapeInfoOf(MaterialPreviewShape shape) noexcept {
    for (const MaterialPreviewShapeInfo& row : MaterialPreviewShapeRows) {
        if (row.shape == shape) {
            return row;
        }
    }

    // 설정 파일의 모르는 값은 리플렉션이 읽을 때 거부한다.
    return MaterialPreviewShapeRows[0];
}

MaterialPreviewChoice
InitialMaterialPreviewChoice(AssetId materialMesh,
                             const MaterialEditorSettings& settings) noexcept {
    if (!materialMesh.IsNull()) {
        return {.shape = MaterialPreviewShape::Mesh, .mesh = materialMesh};
    }

    if (settings.previewShape != MaterialPreviewShape::Mesh) {
        return {.shape = settings.previewShape};
    }

    return settings.previewMesh.IsNull()
               ? MaterialPreviewChoice{}
               : MaterialPreviewChoice{.shape = MaterialPreviewShape::Mesh,
                                       .mesh = settings.previewMesh};
}

} // namespace rocks::editor
