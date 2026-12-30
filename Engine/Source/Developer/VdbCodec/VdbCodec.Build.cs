using Rocks.Build;
using Rocks.Build.Rules;

// Reader for OpenVDB files (Docs/Design/Renderer section 48.11, stage SVT5a): the grid list, the active leaves and tiles, the background
// values and the transforms of 5-4-3 trees of half, float and double scalars and vectors. Own code, no OpenVDB library: only the zlib and
// LZ4 decoders of Compression are used, so every host reads the same values.
// Developer module: the sparse volume texture importers use it, shipping runtime targets do not.
public sealed class VdbCodec : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "VdbCodec";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Core"];

    protected override string[] PrivateDependencies => ["Compression"];
}
