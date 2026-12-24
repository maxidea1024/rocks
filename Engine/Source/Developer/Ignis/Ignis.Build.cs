using Rocks.Build;
using Rocks.Build.Rules;

// Ignis module (Docs/Design/Ignis section 3.2): the editor side of the Ignis static lighting baker. Stage IG3d adds the bake scene
// extraction (section 14.8.4): it walks the World, opens mesh and texture sources in the editor package set, builds the bake LODs and
// produces the BakeScene, the per level target tables and the bake diagnostics. Stage IG4 adds the material bake (section 14.9). Later
// stages add the worker launch, the publish step and the bake-lighting commandlet.
public sealed class Ignis : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "Ignis";

    protected override UnityMode Unity => UnityMode.On;

    // IgnisCore: the BakeScene types and the diagnostic codes. StaticLighting: the bake keys. StaticLightingTypes: the bake settings.
    // World: the EntityRef of a diagnostic and the World the extraction reads. AssetDatabase: the editor package set the sources open
    // from. Core: containers and results. ObjectRuntime: asset ids and handles. Task: the scheduler the options carry. TargetProfiles:
    // the texture build profile the options carry (section 14.8.4, decision IGD41). StaticLightingWorld: the lighting validity hook
    // IgnisValidityProvider implements (section 14.9.10) and MakeLightBakeKey. Progress: the task the worker progress is shown under.
    // Localization: the Text a bake diagnostic is shown as (section 14.16.5) and the progress texts of a session (section 14.16.4).
    protected override string[] PublicDependencies =>
        ["Core", "ObjectRuntime", "IgnisCore", "StaticLighting", "StaticLightingTypes", "World", "AssetDatabase", "Task",
            "TargetProfiles", "StaticLightingWorld", "Progress", "Localization"];

    // WorldIntegration: the static mesh components. Mesh and MeshTools: the static mesh asset, the
    // bake LOD build, the lightmap restrictions, the UV check and the shared LOD comparison. AssetRuntime: the mesh package bulk.
    // Material: the engine default surface material that stands in for an empty slot. Texture and TextureTools: the sky cube and IES
    // texture assets, their build values and the cooked decode. Terrain: the terrain components the extraction reports (IGN010).
    // MaterialCook, MaterialCompiler, MaterialSchema, NodeGraph and ShaderCore: the material bake translation (section 14.9.1 — the
    // translation input assembly, the lightBake translation, the context value table, the translation diagnostics and the format
    // facts). AssetCooker: the dependency opener over the editor package set. DeterministicMath: the material evaluator's
    // transcendental functions (section 14.9.2 — the same bits on every machine). RenderBase: the noise lookup tables the
    // evaluator samples directly for the Noise LUT functions (section 14.9.2 "library").
    // Renderer: the atmosphere sun selection and the ground transmittance the runtime multiplies into the sun color (section 14.10.3).
    // AssetNugget and Serialization: the surface cache keys, records and value bytes (section 14.9.9, stage IG4a5d).
    // IgnisCpu: the ray queries of the captured sky (section 14.12.2, decision IGD86).
    // MaterialRuntime: the constant program evaluation the runtime uses, so parameter expressions bake to the values the screen shows
    // (section 14.9.3, decision IGD56).
    // LevelAssets: the level asset the publish step links to its lighting data (section 14.16.2).
    // LevelAssetsEditor: the index tag that names the lighting data of a closed level (section 14.16.2) and the streaming cells the
    // atlases are grouped by (section 14.17.3). ContentHashing: the owner id of a placement inside a level instance (section 14.17.3).
    protected override string[] PrivateDependencies =>
        ["WorldIntegration", "Renderer", "Mesh", "MeshSource", "MeshTools", "AssetRuntime", "Material", "Texture",
            "TextureTools", "Terrain", "MaterialCook", "MaterialCompiler", "MaterialSchema", "NodeGraph", "ShaderCore", "AssetCooker",
            "DeterministicMath", "RenderBase", "MaterialRuntime", "IgnisCpu", "AssetNugget", "Serialization", "LevelAssets",
            "LevelAssetsEditor", "ContentHashing"];
}
