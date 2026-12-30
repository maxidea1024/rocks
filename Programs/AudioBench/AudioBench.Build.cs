using Rocks.Build;
using Rocks.Build.Rules;

// Audio load measurement executable (Docs/Design/AudioSystem section 3.50.10 AU9d). Not part of the product runtime. Runs the audio engine
// with threaded render on the real output device or the Null timer output, sweeps voice and stream counts or soaks one normal load, and
// reports AudioRT render time and wake latency against the block period. AudioTools encodes the Opus stream clips in memory and AudioOpus
// decodes them; AudioMiniaudio is the device backend. The machine description (CPU name, OS, CPU frequency, power) is Private/Win64 on
// Windows, Private/Mac on macOS and Private/Generic elsewhere.
// Build with `dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=AudioBench -p:Configuration=Development`.
public sealed class AudioBenchProgram : ModuleRules
{
    public override NativeModuleInput Configure(BuildContext context)
    {
        string kept = context.Platform switch
        {
            NativePlatform.Windows => "Win64",
            NativePlatform.MacOS => "Mac",
            _ => "Generic"
        };
        string[] platformFolders = ["Win64", "Mac", "Generic"];
        return new()
        {
            Name = "AudioBench",
            ModuleDirectory = "Programs/AudioBench",
            Kind = NativeModuleKind.Executable,
            Sources = context.Sources("Programs/AudioBench/Private")
                .Where(source => platformFolders.All(folder => folder == kept ||
                    !source.Replace('\\', '/').Contains($"/Private/{folder}/", StringComparison.Ordinal)))
                .ToArray(),
            PublicDependencies = ["Launch", "HostConfig", "Engine", "EngineAudio", "Audio", "AudioAssets", "AudioMiniaudio", "AudioOpus", "SoundGraph",
                "AudioTools", "Collision"],
            SystemLibraries = context.Platform == NativePlatform.Windows ? ["advapi32", "powrprof"] : []
        };
    }
}
