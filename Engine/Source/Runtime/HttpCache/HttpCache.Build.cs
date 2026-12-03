using Rocks.Build;
using Rocks.Build.Rules;

// Optional persistent response caching for HTTP GET consumers.
public sealed class HttpCache : EngineModuleRules
{
    protected override string ModuleName => "HttpCache";

    protected override string[] PublicDependencies => ["Core", "HttpRequest"];

    protected override string[] PrivateDependencies => ["Task", "ContentHashing"];
}
