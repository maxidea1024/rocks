using Rocks.Build;
using Rocks.Build.Rules;

// UDP sockets of game networking (Docs/Design/GameNetworking section 3.1, stage NW1): the Win64 and POSIX backends, the in-process memory network,
// the network condition simulator (section 10.9), host name resolution, the list of network interfaces and the net.socket.* statistics. Depends on Core layer modules and NetBase
// only, so tool programs such as the matchmaking server use it without the engine. It knows no CVars; NetTransport registers net.socket.* and net.sim.*.
public sealed class NetSocket : EngineModuleRules
{
    protected override string ModuleName => "NetSocket";

    // Unity build: this module passes the unity collision policy checks (Docs/Design/UnityBuildPch.ko.md section 9.3).
    protected override UnityMode Unity => UnityMode.On;

    protected override string[] PublicDependencies => ["NetBase"];

    // Shared sources include "SocketApi.h" from the platform folder: Private/Win64 wraps winsock2.h in the Windows SDK header pair and Private/Posix
    // includes the BSD socket headers.
    protected override IReadOnlyList<string> PrivateIncludeDirectories(BuildContext context) =>
        [context.PathInRoot($"{ModuleDirectory}/Private/{(context.Platform == NativePlatform.Windows ? "Win64" : "Posix")}")];

    public override NativeModuleInput Configure(BuildContext context)
    {
        bool windows = context.Platform == NativePlatform.Windows;
        // Batch uses recvmmsg and sendmmsg (Android, and Linux once it is a build platform); Single is one system call per datagram (macOS, iOS).
        string[] folders = windows ? ["/Private/Win64/"]
            : context.Platform == NativePlatform.Android ? ["/Private/Posix/Batch/"]
            : ["/Private/Posix/Single/"];
        var module = base.Configure(context);
        return module with
        {
            Sources = module.Sources.Where(source => IsSelected(source, folders, windows)).ToArray(),
            SystemLibraries = windows ? ["ws2_32", "iphlpapi"] : []
        };
    }

    private static bool IsSelected(string source, string[] folders, bool windows)
    {
        string normalized = source.Replace('\\', '/');
        bool nested = normalized.Contains("/Private/Posix/Batch/", StringComparison.OrdinalIgnoreCase) ||
            normalized.Contains("/Private/Posix/Single/", StringComparison.OrdinalIgnoreCase);
        if (nested || normalized.Contains("/Private/Win64/", StringComparison.OrdinalIgnoreCase))
        {
            return folders.Any(folder => normalized.Contains(folder, StringComparison.OrdinalIgnoreCase));
        }

        return !windows || !normalized.Contains("/Private/Posix/", StringComparison.OrdinalIgnoreCase);
    }
}
