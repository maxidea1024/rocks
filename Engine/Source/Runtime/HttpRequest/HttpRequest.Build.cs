using Rocks.Build;
using Rocks.Build.Rules;

// Runtime HTTP request and response types. The implementation does not expose its transport backend.
public sealed class HttpRequest : EngineModuleRules
{
    protected override string ModuleName => "HttpRequest";

    protected override string[] PublicDependencies => ["Core"];

    // The curl backend includes "CurlApi.h" from the platform folder: Private/Win64 wraps curl.h in the Windows SDK header pair, and
    // Private/Posix (macOS, iOS, Android) includes it as is.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) => context.Platform switch
    {
        NativePlatform.Windows when context.Architecture == NativeArchitecture.X64 => [context.PathInRoot($"{ModuleDirectory}/Private/Win64")],
        NativePlatform.MacOS or NativePlatform.IOS or NativePlatform.Android => [context.PathInRoot($"{ModuleDirectory}/Private/Posix")],
        _ => []
    };

    public override NativeModuleInput Configure(BuildContext context)
    {
        // Transfer backend: libcurl multi (Private/Curl) on Windows x64 (Schannel), macOS, iOS and Android (Mbed TLS), shared with
        // Private/HttpClientWorker.cpp. The other platforms build Private/Unsupported instead.
        bool hasCurl = (context.Platform == NativePlatform.Windows && context.Architecture == NativeArchitecture.X64) ||
            context.Platform is NativePlatform.MacOS or NativePlatform.IOS or NativePlatform.Android;
        string backend = hasCurl ? "Curl" : "Unsupported";
        bool hasBackend = hasCurl;
        var module = base.Configure(context);
        return module with
        {
            Sources = module.Sources.Where(source =>
                IsPlatformSource(source, backend) ||
                (PlatformFolders.All(folder => !IsPlatformSource(source, folder)) &&
                 (hasBackend || !source.Replace('\\', '/').EndsWith("/Private/HttpClientWorker.cpp", StringComparison.OrdinalIgnoreCase)))).ToArray(),
            PrivateDependencies = hasCurl ? ["LibCurl"] : [],
            // Tells dependents (tests) whether HttpClient has a transfer backend here (without one Initialize returns
            // Unsupported) and whether it is the libcurl one (curl-level tests).
            PublicDefines = [.. module.PublicDefines, $"ROCKS_HTTPREQUEST_CURL_BACKEND={(hasCurl ? 1 : 0)}",
                $"ROCKS_HTTPREQUEST_BACKEND={(hasBackend ? 1 : 0)}"]
        };
    }

    private static readonly string[] PlatformFolders = ["Curl", "Unsupported", "Win64", "Posix"];

    private static bool IsPlatformSource(string source, string folder)
    {
        string normalized = source.Replace('\\', '/');
        return normalized.Contains("/Private/" + folder + "/", StringComparison.OrdinalIgnoreCase);
    }
}
