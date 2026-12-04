using Rocks.Build;
using Rocks.Build.Rules;

// Runtime raster decoding shared by games and developer image importers.
public sealed class RasterCodec : EngineModuleRules
{
    protected override string ModuleName => "RasterCodec";

    protected override string[] PublicDependencies => ["Core"];

    protected override string[] PrivateDependencies => ["Compression", "LibJpegTurbo"];
}
