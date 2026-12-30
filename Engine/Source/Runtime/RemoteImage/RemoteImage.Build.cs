using Rocks.Build;
using Rocks.Build.Rules;

// Asynchronous URL images for game and editor clients.
public sealed class RemoteImage : EngineModuleRules
{
    protected override string ModuleName => "RemoteImage";

    protected override string[] PublicDependencies => ["Core"];

    protected override string[] PrivateDependencies => ["HttpCache", "RasterCodec", "Task"];
}
