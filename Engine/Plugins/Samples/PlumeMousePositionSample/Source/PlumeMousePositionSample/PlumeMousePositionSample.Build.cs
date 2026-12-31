using Rocks.Build.Rules;

// Plume external data port sample (Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md section 9.23.4, stage PU8h2): the
// MousePositionPort class, its descriptor and runtime, registered as a Plume engine module port when the module starts (counterpart of the UE
// ExampleCustomDataInterface plugin). The plugin descriptor gives the module type: ClientOnly, because dedicated server targets do not link
// EnginePlume. It is disabled by default; the engine test targets enable it. Plugin modules may depend on engine modules, never the reverse
// (Docs/Design/BuildTargets BD39). Generated headers are <PlumeMousePositionSample/<Header>.generated.h>; the module entry registers the
// reflected types, and the identity spec is PlumeMousePositionSample.rocksids.json.
public sealed class PlumeMousePositionSample : PluginModuleRules
{
    protected override string ModuleName => "PlumeMousePositionSample";

    // Core and ObjectRuntime: Result, Allocator and the reflected port class. Plume: the PlumeDataPort base in the public header.
    protected override string[] PublicDependencies => ["Core", "ObjectRuntime", "Plume"];

    // PlumeVm: the VM external function context. EnginePlume: the effect World subsystem of a system instance. World and Gameplay: the
    // controllers of the World and the PlayerController mouse position and viewport size.
    protected override string[] PrivateDependencies => ["PlumeVm", "EnginePlume", "World", "Gameplay"];
}
