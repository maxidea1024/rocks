using Rocks.Build;
using Rocks.Build.Rules;

// OS boundary module for memory, files, threads, clocks and the like. The public interface is platform independent and implementations
// live in Private/<Platform>/. POSIX platforms build the shared Posix implementation together with OS hooks (Apple and Android).
public sealed class PlatformBase : CoreModuleRules
{
    protected override string ModuleName => "PlatformBase";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["Base"];

    public override NativeModuleInput Configure(BuildContext context)
    {
        string backend = $"{ModuleDirectory}/Private";
        return new()
        {
            Name = ModuleName,
            ModuleDirectory = ModuleDirectory,
            Unity = UnityFor(context),
            UnityExclude = UnityExclude(context),
            Sources = context.Platform switch
            {
                NativePlatform.MacOS => context.Sources($"{backend}/Mac", $"{backend}/Apple", $"{backend}/Posix",
                    $"{backend}/Common"),
                // iOS shares the Darwin hooks and the Apple path, process query and APK stub with macOS; its own folder holds the
                // unified logging sink and the Unsupported child processes and directory watching (Docs/Design/IosPlatform.ko.md section 4).
                NativePlatform.IOS => context.Sources($"{backend}/IOS", $"{backend}/Apple", $"{backend}/Posix",
                    $"{backend}/Common"),
                NativePlatform.Android => context.Sources($"{backend}/Android", $"{backend}/Posix", $"{backend}/Common"),
                _ => context.Sources($"{backend}/{context.PlatformDirectory}", $"{backend}/Common")
            },
            PublicIncludeDirectories = [context.PathInRoot($"{ModuleDirectory}/Public")],
            // Mac and iOS sources use the sibling Apple shared headers, so they are also inputs of incremental builds.
            PrivateIncludeDirectories = NativePlatforms.IsApple(context.Platform)
                ? [context.PathInRoot($"{backend}/Apple")]
                : [],
            PublicDependencies = PublicDependencies,
            // macOS directory watching (FSEvents) uses the CoreServices framework. Both Apple targets read the preferred UI
            // languages (Platform/UiLanguages.h) with CoreFoundation (CFLocaleCopyPreferredLanguages).
            Frameworks = context.Platform switch
            {
                NativePlatform.MacOS => ["CoreServices", "CoreFoundation"],
                NativePlatform.IOS => ["CoreFoundation"],
                _ => []
            },
            // Android writes the system log (logcat) through liblog (Platform/SystemLog.h). Windows waits on addresses
            // (WaitOnAddress, WakeByAddressSingle) from Synchronization.lib for WaiterSignal (Docs/Design/Synchronization section 7.3).
            // Windows opens URLs (Platform/LaunchUrl.h) with shell32 (ShellExecuteExW) and shlwapi (AssocQueryStringW), and
            // reveals files in Explorer (Platform/RevealInFileManager.h) with shell32. Local channels (Platform/LocalChannel.h)
            // restrict their pipes to the current user with advapi32 (token and security descriptor functions).
            SystemLibraries = context.Platform switch
            {
                NativePlatform.Android => ["log"],
                NativePlatform.Windows => ["Synchronization", "shell32", "shlwapi", "advapi32"],
                _ => []
            }
        };
    }
}
