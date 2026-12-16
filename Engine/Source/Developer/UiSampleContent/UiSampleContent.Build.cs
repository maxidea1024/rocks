using Rocks.Build;
using Rocks.Build.Rules;

// UI sample content tools (Docs/Design/UiToolkit/51-Ut5Completion/51.05-Ug1Design.ko.md section 51.5 "Sandbox HUD"): the ui-sample-content command of
// RocksCommandlet writes the Sandbox HUD widget asset through the asset service, and BuildSandboxHud builds its widget tree.
// Developer module: the commandlet program and EngineTests link it, shipping runtime targets do not (UiWidget stays free of tools).
public sealed class UiSampleContent : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiSampleContent";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Core: the commandlet output and Result types in the public headers. UiWidget: ObjectRegistry and ObjectHandle of BuildSandboxHud.
    protected override string[] PublicDependencies => ["Core", "UiWidget"];

    // AssetCommandlets: the asset session (OpenSession, write lock) and the shared command output helpers. AssetDatabase: the package set
    // (Create, MarkDirty, Save), logical paths and AssetService::Delete for --replace.
    protected override string[] PrivateDependencies => ["AssetCommandlets", "AssetDatabase"];
}
