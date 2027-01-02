using Rocks.Build;
using Rocks.Build.Rules;

// Sparks functions of ScreenCanvasComponent that take a RenderTarget or a DynamicMaterial (Docs/Design/ScreenCanvas.ko.md section 12.4). Those are
// host values, not engine types, so reflection cannot expose them and a script bridge defines them (Docs/Design/ScriptRuntime/
// 59-PluginBridges.ko.md). Runtime, so that dedicated servers link the same scripts.
public sealed class ScreenCanvasScript : PluginModuleRules
{
    protected override string ModuleName => "ScreenCanvasScript";

    protected override UnityMode Unity => UnityMode.On;

    // ScriptGame: the bridge base. SparksVm: the host function types. ScriptWorld: the session extension.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "ScriptGame", "ScriptWorld", "SparksVm"];

    // ModuleLoader: the module object offers the bridge in the ScriptBridgeCatalog. ScreenCanvasBase: the component. ScriptRendering: the render
    // target and material values. ScriptRuntime: the host function definitions. World: the World that the session is bound to.
    protected override string[] PrivateDependencies => ["ModuleLoader", "ScreenCanvasBase", "ScriptRendering", "ScriptRuntime", "World"];
}
