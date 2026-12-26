using Rocks.Build;
using Rocks.Build.Rules;

// Sparks world streaming bridge (Docs/Design/ScriptRuntime/52-EI4e.ko.md sections 52.3 to 52.5): a script session extension that defines
// `Actor.Teleport`, which waits until the streaming cells at the destination are in the world and then moves the actor, the world layer
// functions of `World`, and `World.Prefetch`. ScriptWorld and World do not depend on world streaming. Engine layer module.
public sealed class ScriptStreaming : EngineModuleRules
{
    protected override string ModuleName => "ScriptStreaming";

    protected override UnityMode Unity => UnityMode.On;

    // ScriptWorld for the session extension, ScriptRuntime and SparksVm for the host function types, World for the streaming source provider.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "SparksVm", "ScriptRuntime", "ScriptWorld", "World"];

    // WorldStreaming: the layer states and the readiness of cells. ScriptAssets: the asset ID of a world layer value.
    protected override string[] PrivateDependencies => ["ScriptAssets", "WorldStreaming"];
}
