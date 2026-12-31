using Rocks.Build;
using Rocks.Build.Rules;

// Sparks terrain bridge (Docs/Design/Terrain section 18.8): a script session extension that defines `TerrainBrush.Input` and
// `TerrainBrush.Output`, the render targets that a script brush reads and draws. Terrain does not depend on scripts. Engine layer module.
public sealed class ScriptTerrain : EngineModuleRules
{
    protected override string ModuleName => "ScriptTerrain";

    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, SparksVm for the host function types.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptWorld"];

    // ScriptRuntime for the host function definitions, ScriptRendering for the render target values, Terrain for the brush, World for the
    // World that the session is bound to.
    protected override string[] PrivateDependencies => ["ScriptRuntime", "ScriptRendering", "Terrain", "World"];
}
