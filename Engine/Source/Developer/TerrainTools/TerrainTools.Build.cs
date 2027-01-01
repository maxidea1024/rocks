using Rocks.Build;
using Rocks.Build.Rules;

// Terrain tools (Docs/Design/Terrain, TND2): the editor and cook side of the terrain. Stage TN1b is the CPU edit layer merge of
// heights (TerrainMerge::MergeHeights — the UE batched merge formulas with per layer 16 bit quantization), the vertex normals
// (TerrainMerge::ComputeNormals — the six triangle average of the UE GenerateNormalsPS) and the 14 bit alpha codec of the alpha
// blended layers (TerrainAlphaCodec). Stage TN1c adds the weight merge (TerrainMerge::MergeWeights) and stage TN1d1 the heightmap
// render data (TerrainRenderData — texel layout, mips, bounds and the shared texture placement of TerrainHeightmapSharing).
// Stage TN1d2 adds the weightmap channel allocation of a component batch (TerrainWeightmapLayout — the UE import rules) and
// the weightmap texture assembly (TerrainRenderData::BuildWeightmapMips). Stage TN1e adds TerrainEditData, the rectangle
// read and write access to a component batch (shared border vertices, change sink, combined reads, shared vertex
// reconciliation). Stage TN1f measured the merge budgets with Programs/TerrainBench and merges the weights in 256 vertex chunks,
// one paint layer plane at a time. Stage TN2d1 adds the World side (TerrainTools/World): TerrainWorldEdit fills TerrainEditData from
// the terrain index of a World and TerrainWorldMerge processes the merge requests (heights, normals, bounds, weights, weightmap
// allocations, query notification). Stage TN3b adds TerrainCollisionBuild (TerrainTools/Collision): the collision heights, dominant
// layers, cell materials and material table of a terrain collision component. Stage TN6b3 adds the height file formats
// (TerrainTools/Files): PNG, R16 and RAW, tiled files, and the terrain size that fits a file.
// Stage TN7a adds the brushes (TerrainTools/Brush) and the sculpt formulas (TerrainTools/Sculpt) with their World stroke.
// Stage TN7f2 adds the region box and its copy and paste (TerrainTools/Region).
// Stage TN10a2 adds the raster of the terrain splines and the update of the spline edit layer (TerrainTools/Spline).
// Stages TN12a2 and TN12a3 add the cook of the terrain components of a level and their collision (TerrainTools/Cook).
// Stage TN11e1 adds the grass maps to the cooked components and the cook processor of the grass types.
// Stage TN10b1 adds the sockets of the control point meshes to the spline edits (TerrainSplineMeshSource) and to the spline text.
// Stage TN10b2 adds the placement of the spline meshes and the actors that hold them (TerrainSplineMeshUpdate).
// Stage TN15f2 adds the Polyte meshes of the terrain (TerrainTools/Polyte): the triangles of a group of components and the
// derived asset generator that makes the static mesh of a group.
// Games carry only cooked data, so none of this is in the runtime Terrain module.
public sealed class TerrainTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "TerrainTools";

    protected override UnityMode Unity => UnityMode.On;

    // Terrain: the height codec and the size rules the merge follows. ObjectRuntime: the edit entry point (EditObjects) and the
    // borrows of the World edit bundle. World: the World whose terrain index the World edit bundle and merge processing read.
    // AssetRuntime: the type hook table that takes the level tag hooks (TerrainLevelTags — section 3.10.4).
    // Localization: the messages of the height files (TerrainFileReport) are Text. MetaSchema: the reflected sculpt settings
    // (TerrainSculptValues — section 8.9.3) that the editor shows and saves. LevelAssetsEditor: the component data cooker the
    // product cook registers (TerrainComponentDataCooker — section 9.7.3) and the level node tag hook. Physics: the settings the
    // cooked collision shapes are built with (TerrainCollisionDataCooker — section 9.7.4). Mesh: the static mesh references whose
    // sockets the spline edits ask for (TerrainSplineMeshSource — section 8.13.3). MeshSource: the triangles of the Polyte meshes
    // (TerrainPolyteMesh — section 16.4). Texture and TextureTools: the source pixels of the terrain textures
    // (TerrainTextureReading, TerrainTextureStrips — section 8.12.3).
    protected override string[] PublicDependencies => ["Core", "Localization", "MetaSchema", "ObjectRuntime", "AssetRuntime", "LevelAssetsEditor", "Mesh", "MeshSource", "Physics", "Terrain", "Texture", "TextureTools", "World"];

    // AssetDatabase: TerrainPackageLayers opens the paint layer assets as editor packages (section 14.7.5), and
    // TerrainPackageSplineMeshBoxes the spline meshes (section 8.13.6). TerrainAssetSplineModulation reads the layer infos and
    // textures of the spline falloff modulation from the same packages (section 8.12.3). AssetNugget: the
    // keys of the cooked component rows. RenderData: the height block layout of the terrain render values
    // (Docs/Design/Renderer section 45.2.12). RasterCodec: the PNG height files. ReflectionText: the mesh settings in the
    // spline text (TerrainSplineText). Compression: the clipboard
    // text of a copied region (TerrainRegionText). TerrainMaterial, MaterialCook, MaterialSchema, Material: the terrain cook reads
    // the grass outputs of the terrain material to check the saved grass maps (section 6.8.2). ContentHashing: the key of the
    // values of a spline mesh and the identity of its actor. EngineAssets: the asset manager of the World, which loads the
    // spline meshes to measure them (TerrainSplineWorldMeshBoxes — section 8.13.6). MeshTools: keeps the source mesh of a Polyte
    // mesh in its package (StageMeshSource — section 16.4) and measures the spline meshes of editor packages (BuildStaticMeshBounds —
    // section 8.13.6). TargetProfiles: the targets that cook the Polyte meshes (section 16.8) and the profile those meshes are
    // measured for.
    // ObjectSerialization: the saved values of a script brush, whose hash tells whether its result is stale (section 18.7).
    protected override string[] PrivateDependencies => ["AssetDatabase", "AssetNugget", "Compression", "ContentHashing", "EngineAssets", "Material", "MaterialCook", "MaterialSchema", "MeshTools", "ObjectSerialization", "RasterCodec", "ReflectionText", "RenderData", "TargetProfiles", "TerrainMaterial"];
}
