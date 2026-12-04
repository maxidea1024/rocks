using Rocks.Build;
using Rocks.Build.Rules;

// Rocks Strata host executable (Docs/Design/RocksStrata sections 6 and 16). It only owns the boot order: command line, splash, the engine shader
// host, loading the shell module EditorFramework (DynamicModules - reached through the header-only EditorShellApi), and shutdown. Outside Release it
// carries the development shader provider (like UiDemo); Rocks Strata has no Release configuration.
public sealed class RocksStrataProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        bool shaderProvider = context.Configuration != NativeConfiguration.Release;
        return new()
        {
            Name = "RocksStrata",
            ModuleDirectory = "Programs/RocksStrata",
            Kind = NativeModuleKind.Executable,
            Sources = context.Sources("Programs/RocksStrata/Private"),
            PublicDependencies = ["Launch", "EditorShellApi", "UiWindowHost", "ModuleLoader",
                .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>())],
            DynamicModules = ["EditorFramework"]
        };
    }
}
