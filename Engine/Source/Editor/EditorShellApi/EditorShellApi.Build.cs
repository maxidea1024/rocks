using Rocks.Build;
using Rocks.Build.Rules;

// Public interface of the Rocks Strata shell (Docs/Design/RocksStrata section 16.2). The host executable links this header-only module and reaches
// the shell only through ModuleLoader::Find<EditorShell>("EditorFramework"); EditorFramework is in the host's DynamicModules, so its own headers
// are not on the host's include path (the ModuleLoader DynamicModuleTestApi pattern, UE GetModuleChecked<IMainFrameModule>).
public sealed class EditorShellApi : EngineModuleRules
{
    protected override string Group => "Editor";

    protected override string ModuleName => "EditorShellApi";

    protected override string[] PublicDependencies => ["Core", "GraphicsTypes"];

    protected override bool HasSources => false;
}
