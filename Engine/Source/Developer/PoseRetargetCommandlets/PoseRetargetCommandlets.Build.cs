using Rocks.Build;
using Rocks.Build.Rules;

// The command of the pose retarget tools for the command-line tool (Docs/Design/PoseRetarget/06-ClipTools.ko.md section 6.5, stage RTG6d):
// clip-retarget makes animation clips and compositions for another mesh without the editor. Developer module: the RocksCommandlet program
// registers the command, and EngineTests calls it in process.
public sealed class PoseRetargetCommandlets : EngineModuleRules
{
    protected override string Group => "Developer";

    protected override string ModuleName => "PoseRetargetCommandlets";

    // AssetCommandlets: the asset command context, session and output helpers.
    protected override string[] PublicDependencies => ["AssetCommandlets"];

    // PoseRetargetTools: the retargeting itself. PoseRetarget: the profiles and game values the arguments name. Animation: the types a folder
    // argument collects. Task: the workers of the calculation.
    protected override string[] PrivateDependencies => ["Animation", "PoseRetarget", "PoseRetargetTools", "Task"];
}
