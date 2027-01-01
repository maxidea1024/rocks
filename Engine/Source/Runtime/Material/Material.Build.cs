using Rocks.Build;
using Rocks.Build.Rules;

// Material assets (Docs/Design/MaterialSystem sections 4.2, 4.6 and 19.9 to 19.11, stages MS3a and MS3b): MaterialBase (UE
// UMaterialInterface), Material, MaterialInstance, MaterialFunction, MaterialFunctionInstance and ParameterCollection with their
// fields, and the asset-side value types that hold object references (texture parameter overrides, layer stacks). Cooking data
// (translation results) arrives in stage MS3. Generated headers <Material/...generated.h>, module registration
// rocks::generated::Material::RegisterModuleTypes (called by RegisterMaterialTypes), identity spec Material.rocksids.json.
public sealed class Material : EngineModuleRules
{
    protected override string ModuleName => "Material";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // PhysicsAssets: the material physical material (hard reference, UE PhysMaterial — Docs/Design/PhysicsModule section 7.1.32).
    // CurveAssets: the toon profile ramps (inline curves or curve assets — Docs/Design/ToonShading section 3).
    // Font: the fonts that instances give to font parameters (Docs/Design/MaterialSystem section 6.15).
    // VirtualTextureTypes: the runtime virtual textures a material samples (Docs/Design/VirtualTexture section 7.5).
    protected override string[] PublicDependencies => ["AssetRuntime", "CurveAssets", "Font", "MaterialSchema", "Texture", "PhysicsAssets", "VirtualTextureTypes"];
}
