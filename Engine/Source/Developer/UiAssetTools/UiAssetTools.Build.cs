using Rocks.Build;
using Rocks.Build.Rules;

// UI asset tools (Docs/Design/UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md UG5): the `validate --ui` command of RocksCommandlet checks
// widget assets with the same rules as WidgetAsset::Compile, and the widget asset cook processor rejects an asset that does not compile
// (InvalidWidgetAsset). Developer module: the commandlet program, the product cook processor set and EngineTests link it.
public sealed class UiAssetTools : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "UiAssetTools";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    // Core: the commandlet output types. AssetCooker: the cook processor interface in the public header. UiWidget: the widget asset
    // source base class of EditorPackageWidgetAssetSource (the template library source over the editor package set).
    protected override string[] PublicDependencies => ["Core", "AssetCooker", "UiWidget"];

    // AssetCommandlets and AssetDatabase: the read-only asset session, the index and
    // the package set the command opens widget assets with.
    protected override string[] PrivateDependencies => ["AssetCommandlets", "AssetDatabase"];
}
