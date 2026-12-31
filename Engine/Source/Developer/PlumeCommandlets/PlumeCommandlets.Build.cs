using Rocks.Build;
using Rocks.Build.Rules;

// The commands of the Plume tools for the command-line tool (Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md section
// 10.19.4.4, stage PU6d2): plume-refresh-static-values compiles particle systems and refreshes the saved static values of their renderers.
// Developer module: the RocksCommandlet program registers the command, and EngineTests calls it in process.
public sealed class PlumeCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PlumeCommandlets";

    // AssetCommandlets: the asset command context, session and output helpers.
    protected override string[] PublicDependencies => ["AssetCommandlets"];

    // PlumeCook: the system compile and the refresh of the saved values. Plume: the compiled format reader and the system type.
    protected override string[] PrivateDependencies => ["Plume", "PlumeCook"];
}
