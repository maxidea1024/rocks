using Rocks.Build;
using Rocks.Build.Rules;

// IK rig, pose retarget and motion warping cost measurement executable (Docs/Design/IkRig/05-AssetGame.ko.md section 5.6,
// Docs/Design/PoseRetarget/05-AssetGame.ko.md section 5.7 and Docs/Design/MotionWarping/03-Math.ko.md section 3.7). Not part of the product runtime. Measures one solve and one retarget of a
// 70 bone body for one character and for many, without a World or assets.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PoseBench -p:Configuration=Development`.
public sealed class PoseBenchProgram : ModuleRules
{
    // The common entry layer (Launch) installs crash reporting and turns off OS error dialogs so automated runs never stop at a dialog.
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "PoseBench",
        ModuleDirectory = "Programs/PoseBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/PoseBench/Private"),
        PublicDependencies = ["Launch", "IkRig", "PoseRetarget", "MotionWarping", "ControlRig"]
    };
}
