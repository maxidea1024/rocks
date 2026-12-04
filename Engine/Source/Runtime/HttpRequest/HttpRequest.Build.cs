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
            // Platforms with libcurl build Private/Win64 (the transfer backend); the others build Private/Unsupported.
            Sources = module.Sources.Where(source => IsPlatformSource(source, hasCurl ? "Win64" : "Unsupported") ||
                (!IsPlatformSource(source, "Win64") && !IsPlatformSource(source, "Unsupported"))).ToArray(),
            PrivateDependencies = hasCurl ? ["LibCurl"] : [],
            // Tells dependents (tests) whether HttpClient has a transfer backend here; without one Initialize returns Unsupported.
            PublicDefines = [.. module.PublicDefines, $"ROCKS_HTTPREQUEST_CURL_BACKEND={(hasCurl ? 1 : 0)}"]
        };
    }

    private static bool IsPlatformSource(string source, string folder)
    {
        string normalized = source.Replace('\\', '/');
        return normalized.Contains("/Private/" + folder + "/", StringComparison.OrdinalIgnoreCase);
    }
}
