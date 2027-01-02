using Rocks.Build;
using Rocks.Build.Rules;

// Hierarchical level of detail for streamed levels (Docs/Design/Hlod): the layer asset that says how the far stand-in of a cell is made, and
// the actors and components of the baked result. Mirrors the runtime half of UE 5.8 World Partition HLOD with Rocks names. The bake tools live
// in the HlodBuilder editor plugin and the baked level data in LevelAssets, so the cook does not depend on this module. Generated headers are
// <Hlod/*.generated.h>, module registration is rocks::generated::Hlod::RegisterModuleTypes (called by RegisterHlodTypes), and the identity
// spec is Hlod.rocksids.json.
public sealed class Hlod : EngineModuleRules
{
    // Not ClientOnly, although dedicated servers never load HLOD cells: a connection is refused unless both sides have every actor class
    // (Docs/Design/GameNetworking chapter 6g).
    protected override string ModuleName => "Hlod";

    protected override UnityMode Unity => UnityMode.On;

    // AssetRuntime: the Asset base class. CoreTypeBindings: the Name fields. Material: the material references of the bake settings.
    // World: the actor of the baked result and the stage limit. WorldStreaming: the cells the stand-ins replace.
    // WorldIntegration: the instanced mesh component the stand-ins derive from.
    protected override string[] PublicDependencies => ["AssetRuntime", "CoreTypeBindings", "Material", "World", "WorldIntegration", "WorldStreaming"];

    // Config: the console variables. ModuleLoader: the host services of the module entry. TraceCapture: the transition counters.
    protected override string[] PrivateDependencies => ["Config", "ModuleLoader", "TraceCapture"];
}
