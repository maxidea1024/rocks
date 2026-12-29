#include "MaterialUsages.h"

#include <MaterialSchema/VertexInputUsage.h>

namespace rocks::editor {

namespace {

constexpr MaterialUsage MaterialUsageTable[] = {
    {material::SkinnedMeshVertexInputName,
     Loc("MaterialEditor.Usage.SkeletalMesh", "Skeletal Mesh"),
     Loc("MaterialEditor.UsedWith.SkeletalMesh", "Used with Skeletal Mesh"),
     Loc("MaterialEditor.UsedWith.SkeletalMeshToolTip",
         "Compiles the shaders that skeletal meshes need. The cooker adds this by itself for "
         "materials that a skeletal mesh asset uses.")},
    {material::SkinnedMeshMorphVertexInputName,
     Loc("MaterialEditor.Usage.MorphTargets", "Morph Targets"),
     Loc("MaterialEditor.UsedWith.MorphTargets", "Used with Morph Targets"),
     Loc("MaterialEditor.UsedWith.MorphTargetsToolTip",
         "Compiles the shaders that skeletal meshes with morph targets need. The cooker adds this "
         "by itself for materials that such a mesh asset uses.")},
    {material::SkinnedMeshClothVertexInputName, Loc("MaterialEditor.Usage.Clothing", "Clothing"),
     Loc("MaterialEditor.UsedWith.Clothing", "Used with Clothing"),
     Loc("MaterialEditor.UsedWith.ClothingToolTip",
         "Compiles the shaders that simulated clothing needs. The cooker adds this by itself for "
         "materials that a mesh asset with clothing uses.")},
    {material::SplineMeshVertexInputName, Loc("MaterialEditor.Usage.SplineMesh", "Spline Mesh"),
     Loc("MaterialEditor.UsedWith.SplineMesh", "Used with Spline Mesh"),
     Loc("MaterialEditor.UsedWith.SplineMeshToolTip",
         "Compiles the shaders that meshes bent along a spline need. The cooker adds this by "
         "itself "
         "for spline meshes placed in levels and prefabs. Turn it on for materials that code "
         "assigns while the game runs.")},
    {material::TerrainVertexInputName, Loc("MaterialEditor.Usage.Terrain", "Terrain"),
     Loc("MaterialEditor.UsedWith.Terrain", "Used with Terrain"),
     Loc("MaterialEditor.UsedWith.TerrainToolTip",
         "Compiles the shaders that terrain needs. Terrains compile their own version of the "
         "material, so this is only needed when code draws terrain with the material directly.")},
    {material::PlumeSpriteVertexInputName,
     Loc("MaterialEditor.Usage.PlumeSprites", "Plume Sprites"),
     Loc("MaterialEditor.UsedWith.PlumeSprites", "Used with Plume Sprites"),
     Loc("MaterialEditor.UsedWith.PlumeSpritesToolTip",
         "Compiles the shaders that sprite particles need. The cooker adds this by itself for "
         "materials that a Plume asset uses.")},
    {material::PlumeRibbonVertexInputName,
     Loc("MaterialEditor.Usage.PlumeRibbons", "Plume Ribbons"),
     Loc("MaterialEditor.UsedWith.PlumeRibbons", "Used with Plume Ribbons"),
     Loc("MaterialEditor.UsedWith.PlumeRibbonsToolTip",
         "Compiles the shaders that ribbon particles need. The cooker adds this by itself for "
         "materials that a Plume asset uses.")},
    {material::PlumeMeshVertexInputName,
     Loc("MaterialEditor.Usage.PlumeMeshes", "Plume Mesh Particles"),
     Loc("MaterialEditor.UsedWith.PlumeMeshes", "Used with Plume Mesh Particles"),
     Loc("MaterialEditor.UsedWith.PlumeMeshesToolTip",
         "Compiles the shaders that mesh particles need. The cooker adds this by itself for "
         "materials that a Plume asset uses.")},
    {material::RenderTargetQuadVertexInputName,
     Loc("MaterialEditor.Usage.RenderTarget", "Render Target"),
     Loc("MaterialEditor.UsedWith.RenderTarget", "Used with Render Target"),
     Loc("MaterialEditor.UsedWith.RenderTargetToolTip",
         "Compiles the shaders that draw the material into a render target. Only code knows about "
         "this use, so it must be turned on here. User interface materials do not need it.")},
    {material::StaticMeshVertexInputName, Loc("MaterialEditor.Usage.StaticMesh", "Static Mesh"),
     Loc("MaterialEditor.UsedWith.StaticMesh", "Used with Static Mesh"),
     Loc("MaterialEditor.UsedWith.StaticMeshToolTip",
         "Compiles the shaders that static meshes need. New materials have this on. Turn it off "
         "only for materials that never appear on a static mesh.")},
};

} // namespace

Span<const MaterialUsage> MaterialUsages() noexcept {
    return MaterialUsageTable;
}

const MaterialUsage* FindMaterialUsage(StringView vertexInput) noexcept {
    for (const MaterialUsage& usage : MaterialUsageTable) {
        if (EqualsIgnoringAsciiCase(usage.vertexInput, vertexInput)) {
            return &usage;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
