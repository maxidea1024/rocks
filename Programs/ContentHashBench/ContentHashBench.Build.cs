using Rocks.Build;
using Rocks.Build.Rules;

// Content hash throughput benchmark executable (Docs/Design/ContentHash.ko.md CH-B1): BLAKE3 (active kernel) against the Core SHA-256 on small and
// large inputs. It does not go into the product runtime.
// Build with `dotnet msbuild Rocks.proj /t:Build /p:RocksTarget=ContentHashBench /p:Configuration=Release`.
public sealed class ContentHashBenchProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context) => new()
    {
        Name = "ContentHashBench",
        ModuleDirectory = "Programs/ContentHashBench",
        Kind = NativeModuleKind.Executable,
        Sources = context.Sources("Programs/ContentHashBench/Private"),
        PublicDependencies = ["Launch", "ContentHashing"]
    };
}
