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
            PublicDependencies = ["Launch", "Localization", "TextCatalog", "EditorShellApi", "UiWindowHost", "ModuleLoader", "Graphics", "SplashScreen", "HostConfig", "Progress",
                .. (shaderProvider ? ["DevelopmentShaderProvider"] : Array.Empty<string>())],
            // Progress: the host starts the progress hub before the splash and stops it after the shell (section 28 STD98).
            // Graphics backends are picked at run time through the backend registry (Docs/Design/RocksStrata section 16.12, --graphics=).
            // Feature modules register their panels as shell extensions (section 22, StrataFeatureModules in Main.cpp).
            DynamicModules = ["EditorFramework", "AssetBrowser", "LevelEditor", "Inspector", "SettingsEditor", "GraphView", "D3D11Graphics", "D3D12Graphics", "VulkanGraphics"]
        };
    }
}
