using Rocks.Build;
using Rocks.Build.Rules;

// StaticLightingCook module (Docs/Design/Ignis section 14.6.9, stage IG1c2a): the cooking side of the Ignis baked lighting data. It
// holds the LevelLightingData type hook that tags each lightmap atlas texture with its role (LightBake.HqTexture, LightBake.LqTexture,
// LightBake.ShadowTexture), and the LevelLightingData cook processor that classifies those texture dependencies per target profile and
// writes the cooked package without the texture references the profile does not use (UE LightMap.cpp strips them the same way).
// ProductAssetHooks registers the type hook and ProductCookProcessors the processor. Developer module: the cooker and the editor link
// it, shipping runtime targets do not.
public sealed class StaticLightingCook : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "StaticLightingCook";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the type hook table in the public signature. AssetCooker: the cook processor base and the processor table.
    // TargetProfiles: the lightmap quality fields the classification reads. AssetDatabase: the index entry the classification and
    // ReadLightingForCook read. StaticLighting: the LevelLightingData asset, its atlases and the LightingPart the streamed level cook reads
    // the data into (Docs/Design/Ignis section 14.17.4).
    protected override string[] PublicDependencies => ["Core", "AssetRuntime", "AssetCooker", "AssetDatabase", "StaticLighting", "TargetProfiles"];

    // ObjectRuntime: Registry access and element reference writes. Texture: the Texture2D type of the atlas references.
    protected override string[] PrivateDependencies => ["ObjectRuntime", "Texture"];
}
