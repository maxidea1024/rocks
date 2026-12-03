using Rocks.Build;
using Rocks.Build.Rules;

// Runtime HTTP request and response types. The implementation does not expose its transport backend.
public sealed class HttpRequest : EngineModuleRules
{
    protected override string ModuleName => "HttpRequest";

    protected override string[] PublicDependencies => ["Core"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        bool hasCurl = context.Platform == NativePlatform.Windows && context.Architecture == NativeArchitecture.X64;
        var module = base.Configure(context);
        return module with
        {
            Sources = module.Sources.Where(source => hasCurl
                ? !source.EndsWith("HttpClientUnsupported.cpp", StringComparison.OrdinalIgnoreCase)
                : !source.EndsWith("HttpCurlBackend.cpp", StringComparison.OrdinalIgnoreCase) &&
                  !source.EndsWith("HttpClientWin64.cpp", StringComparison.OrdinalIgnoreCase)).ToArray(),
            PrivateDependencies = hasCurl ? ["LibCurl"] : []
        };
    }
}
