using Rocks.Build;
using Rocks.Build.Rules;

// Commands of the Ignis static lighting baker for the command-line tool (Docs/Design/Ignis section 14.16.5, stage IG7e3): bake-lighting
// bakes the lighting of levels without the editor. Developer module: the RocksCommandlet program registers the command, and EngineTests
// calls it in process.
public sealed class IgnisCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "IgnisCommandlets";

    // AssetCommandlets: the asset command context, session and output helpers. Ignis: the bake session. Progress: the progress output
    // options of the command context.
    protected override string[] PublicDependencies => ["AssetCommandlets", "Ignis", "Progress"];

    // Prefab and PrefabEditor: the prefab placements of an opened level, resolved from the editor package set. LevelAssetsEditor: opening a
    // level into an editor World. MaterialCook: the shader format facts. TargetProfiles: the host profile. StaticLightingTypes and Config:
    // the project settings of static lighting. Localization: the text of a diagnostic. Ai and ScriptWorld: types a level can contain that
    // no asset type module brings in; the command refuses a level with unknown types.
    protected override string[] PrivateDependencies =>
        ["Ai", "Config", "LevelAssetsEditor", "Localization", "MaterialCook", "Prefab", "PrefabEditor", "ScriptWorld", "StaticLightingTypes", "TargetProfiles",
            "World"];
}
