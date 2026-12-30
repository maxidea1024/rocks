using Rocks.Build.Rules;

// IK rig and pose retarget cost measurement target. Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=PoseBench -p:Configuration=Development
public sealed class PoseBenchTarget : TargetRules
{
    public override string Name => "PoseBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["PoseBench"];
}
