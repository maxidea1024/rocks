using Rocks.Build.Rules;

// Audio load measurement target (Docs/Design/AudioSystem section 3.50.10). Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=AudioBench -p:Configuration=Development
public sealed class AudioBenchTarget : TargetRules
{
    public override string Name => "AudioBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // AudioTools (the in-memory Opus stream encode) reads EditorOnly fields (Docs/Design/BuildTargets section 3.4 BS2c).
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["AudioBench"];
}
