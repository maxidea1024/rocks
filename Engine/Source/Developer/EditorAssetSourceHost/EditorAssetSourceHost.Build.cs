using Rocks.Build.Rules;

// Editor asset source host (Docs/Design/RocksStrata section 39, STD211): opens the source-only hook table, cook processors, nugget cache and
// scheduler, initializes the editor asset source, attaches the material shader bundle listener and registers the prepare service. Sandbox
// and the Strata shell share it. EditorAssetSourceProject opens a read-only project asset session for hosts without one (Sandbox).
// Developer module: editor only. The device shader format is passed by the caller (no RenderBase dependency).
public sealed class EditorAssetSourceHost : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "EditorAssetSourceHost";

    // EditorAssetSource and AssetDatabase for the source and the project session in the public headers, MaterialCook and ShaderCore for the
    // material parts of the processor setup (bundle table, rebuilder, format facts).
    protected override string[] PublicDependencies => ["Core", "EditorAssetSource", "AssetDatabase", "MaterialCook", "ShaderCore"];

    // AssetCooker, TargetProfiles and AssetNugget for the cook configuration, ProductAssetHooks and ProductCookProcessors for the default
    // registrations, ModuleLoader for the cooker module and the service table, Config for the processor settings context, Projects for
    // the engine and project directories. ObjectRuntime for the source-only type registry, ScriptLevelHooks, ScriptGame and ContentHashing for
    // the Sparks program the source cooks with (Docs/Design/ScriptRuntime/54-EI11.ko.md section 54.6). Ai, EnginePlume, ScriptWorld and
    // WorldStreaming are the level type modules the project session starts (AssetDatabase LevelTypeModules, Docs/Design/Plume/10-Renderers/
    // 10.20-Pu6eSandboxScene.ko.md PUD457).
    protected override string[] PrivateDependencies =>
        ["AssetRuntime", "AssetCooker", "AssetNugget", "TargetProfiles", "ProductAssetHooks", "ProductCookProcessors", "ModuleLoader", "Config",
            "ReflectionText", "Task", "Projects", "ObjectRuntime", "ScriptLevelHooks", "ScriptGame", "ContentHashing", "Ai", "EnginePlume",
            "ScriptWorld", "WorldStreaming"];
}
