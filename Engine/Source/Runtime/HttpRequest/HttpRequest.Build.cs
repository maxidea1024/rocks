using Rocks.Build;
using Rocks.Build.Rules;

// Runtime HTTP request and response types. The implementation does not expose its transport backend.
public sealed class HttpRequest : EngineModuleRules
{
    protected override string ModuleName => "HttpRequest";

    protected override string[] PublicDependencies => ["Core"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        // Transfer backends: libcurl multi on Windows x64 (Private/Win64), NSURLSession on macOS (Private/Mac).
        // Both share Private/HttpClientWorker.cpp; the other platforms build Private/Unsupported instead.
        bool hasCurl = context.Platform == NativePlatform.Windows && context.Architecture == NativeArchitecture.X64;
        bool hasApple = context.Platform == NativePlatform.MacOS;
        string backend = hasCurl ? "Win64" : hasApple ? "Mac" : "Unsupported";
        bool hasBackend = hasCurl || hasApple;
        var module = base.Configure(context);
        return module with
        {
            Sources = module.Sources.Where(source =>
                IsPlatformSource(source, backend) ||
                (PlatformFolders.All(folder => !IsPlatformSource(source, folder)) &&
                 (hasBackend || !source.Replace('\\', '/').EndsWith("/Private/HttpClientWorker.cpp", StringComparison.OrdinalIgnoreCase)))).ToArray(),
            PrivateDependencies = hasCurl ? ["LibCurl"] : [],
            Frameworks = hasApple ? ["Foundation"] : [],
            // Tells dependents (tests) whether HttpClient has a transfer backend here (without one Initialize returns
            // Unsupported) and whether it is the libcurl one (curl-level tests).
            PublicDefines = [.. module.PublicDefines, $"ROCKS_HTTPREQUEST_CURL_BACKEND={(hasCurl ? 1 : 0)}",
                $"ROCKS_HTTPREQUEST_BACKEND={(hasBackend ? 1 : 0)}"]
        };
    }

    private static readonly string[] PlatformFolders = ["Win64", "Mac", "Unsupported"];

    private static bool IsPlatformSource(string source, string folder)
    {
        string normalized = source.Replace('\\', '/');
        return normalized.Contains("/Private/" + folder + "/", StringComparison.OrdinalIgnoreCase);
    }
}
