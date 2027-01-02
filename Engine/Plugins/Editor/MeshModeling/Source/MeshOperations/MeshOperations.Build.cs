using Rocks.Build;
using Rocks.Build.Rules;

// Mesh calculations without a window (Docs/Design/MeshModeling section 1.2): an operation takes a DynamicMesh and changes it, on any thread.
public sealed class MeshOperations : PluginModuleRules
{
    protected override string ModuleName => "MeshOperations";

    protected override UnityMode Unity => UnityMode.On;

    // AnimationRuntime: the skinning matrices of a pose.
    protected override string[] PublicDependencies => ["AnimationRuntime", "Core", "DynamicMesh"];
}
