using Rocks.Build;
using Rocks.Build.Rules;

// Optional persistent response caching for HTTP GET consumers.
public sealed class HttpCache : EngineModuleRules
{
    protected override string ModuleName => "HttpCache";

    // Task is public: CachedHttpClient::Initialize takes a WorkerScheduler.
    protected override string[] PublicDependencies => ["Core", "HttpRequest", "Task"];

    protected override string[] PrivateDependencies => ["ContentHashing"];
}
