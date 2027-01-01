using Rocks.Build;
using Rocks.Build.Rules;

// Material cooking (Docs/Design/MaterialSystem section 12.8, stage MS3): gathering the translation inputs of a material from the
// open editor packages (functions, other materials, color curves, curve atlases, texture facts, parameter collection layouts),
// the reference sync that fills Material.referencedTextures and parameterCollections, the translation nugget and the material
// cook processor. Developer module: the cooker and the editor link it, shipping runtime targets do not.
public sealed class MaterialCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "MaterialCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Material for the asset classes and the graph reference collection, MaterialCompiler for the translator input types and the
    // source provider interface, AssetCooker for the cook processor interface and the dependency opener, ShaderCore for the
    // library bundle id of a shader set (MaterialShaderBundleId).
    // ShaderCompiler for the material shader bundle source interface (MS3d4).
    // EditorAssetSource for the editor package source listener (EditorSourceMaterialBundles, MaterialSystem 11.6 MDS-2).
    protected override string[] PublicDependencies => ["Core", "Material", "MaterialSchema", "MaterialCompiler", "AssetCooker", "AssetRuntime", "AssetNugget", "ShaderCore", "ShaderCompiler", "AssetDatabase", "EditorAssetSource", "TargetProfiles"];

    // Texture, CurveAssets and CurveAtlas for reading the referenced assets, ObjectRuntime for Registry access.
    // ShaderCompilerCommon and HostConfig for reading the shader format definitions, ModuleLoader for the module lifetime object
    // that registers the bundle source. PhysicsAssets checks the class of the physical materials a graph references
    // (Docs/Design/Terrain 14.6.3). VirtualTextureTypes for the content of the runtime virtual textures a graph reads. Font for the pages of the fonts a
    // graph reads.
    protected override string[] PrivateDependencies => ["ContentHashing", "Texture", "CurveAssets", "CurveAtlas", "Curves", "Font", "ObjectRuntime", "ObjectSerialization", "NodeGraph", "NodeGraphTools", "PhysicsAssets", "ReflectionText", "ShaderCompilerCommon", "HostConfig", "ModuleLoader", "PlatformBase", "VirtualTextureTypes"];
}
