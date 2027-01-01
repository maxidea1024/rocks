using Rocks.Build.Rules;

// Request API of the RenderTrace plugin (Docs/Design/MaterialSystem section 21.8, stage RT5): RenderTraceSubsystem asks which physical material a
// surface material shows where a ray hits it, the counterpart of FRenderTraceQueue. The drawing is part of the renderer.
public sealed class RenderTrace : PluginModuleRules
{
    protected override string ModuleName => "RenderTrace";

    // World: the subsystem base. WorldIntegration: the request and result values. Collision: the default surface type.
    protected override string[] PublicDependencies => ["Core", "Collision", "World", "WorldIntegration"];

    // AssetRuntime, EngineAssets, PhysicsAssets: the loaded physical material whose surface type the result carries. Config: the console
    // variable. ModuleLoader: the module object offers RenderTraceSubsystem in the World subsystem catalog.
    protected override string[] PrivateDependencies => ["AssetRuntime", "Config", "EngineAssets", "ModuleLoader", "ObjectRuntime", "PhysicsAssets"];
}
