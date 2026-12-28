using Rocks.Build;
using Rocks.Build.Rules;

// Texture streaming (Docs/Design/TextureStreaming.ko.md). ResidencyPlanner decides how many mips every streaming texture should keep on the
// device (section 4, stage TS1): needed mips from use records and viewpoints, the pool budget and the list of mip transfers. It knows no device,
// World or asset object, so it runs on any host with plain values. MakeStreamingTextureDesc turns a cooked Texture asset into those values.
// Engine Runtime module: Core, Texture (cooked mip metadata and texture settings) and Task (ParallelFor over the use records).
public sealed class TextureStreaming : EngineModuleRules
{
    protected override string ModuleName => "TextureStreaming";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    // Not used by the public headers beyond forward declarations, so dependents do not see them (Docs/Design/BuildTargets section 3.5 BS3b).
    protected override string[] PrivateDependencies => ["Task", "Texture"];
}
