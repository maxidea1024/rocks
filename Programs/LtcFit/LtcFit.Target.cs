using Rocks.Build.Rules;

// GGX LTC table fitter target (Docs/Design/Renderer section 32.14 RS9e2a). Fit with Release:
//   dotnet out/dotnet/bin/Rocks.Build.Cli/Debug/net10.0/Rocks.Build.Cli.dll build --root . --configuration Release --target LtcFit
public sealed class LtcFitTarget : TargetRules
{
    public override string Name => "LtcFit";

    // Development tool executable (not subject to the Release exclusion policy).
    public override TargetType Type => TargetType.Program;

    public override IReadOnlyList<string> Modules => ["LtcFit"];
}
