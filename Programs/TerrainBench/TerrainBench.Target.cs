using Rocks.Build.Rules;

// Terrain edit cost measurement target (Docs/Design/Terrain section 12.5). Measure with Development (-O2) or higher:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=TerrainBench -p:Configuration=Development
public sealed class TerrainBenchTarget : TargetRules
{
    public override string Name => "TerrainBench";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    // TerrainTools edits the component edit data (TerrainComponentEditData), which only exists with editor data.
    public override bool WithEditorData => true;

    public override IReadOnlyList<string> Modules => ["TerrainBench"];
}
