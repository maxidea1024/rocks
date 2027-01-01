using System.Collections.Concurrent;
using System.Text;
using Rocks.Build;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 정책 검사들이 저장소를 한 번만 훑고 파일을 한 번만 읽어 나눠 쓰게 한다. 검사 수십 개가 저마다 같은 소스 3만 개를 다시 열면 시간 대부분이
/// 파일을 여는 기다림이 된다. <see cref="Share"/>로 켠 동안만 기억하고, 켜지 않으면 매번 디스크를 읽는다(파일을 고치며 부르는 시험).
/// 사용 예: <c>using (PolicySources.Share(root)) { PolicyChecks.Runtime(root); PolicyChecks.TestAccess(root); }</c>
/// </summary>
public sealed class PolicySources : IDisposable
{
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    private static volatile PolicySources? shared;

    private readonly string root;

    // 검사들은 같은 목록을 같은 순서로 나란히 읽는다. Lazy가 없으면 같은 파일을 동시에 여러 번 읽는다.
    private readonly ConcurrentDictionary<string, Lazy<byte[]>> contents = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, Lazy<IReadOnlyList<string>>> lists = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<(string Assembly, NativePlatform Platform, NativeArchitecture Architecture, NativeConfiguration Configuration),
        Lazy<LoadedRuleSet>> rules = new();

    // 규칙 평가들이 같은 소스 폴더를 다시 읽지 않게 한다.
    private readonly SourceTreeSnapshot tree = new();

    // 소스 최상위 폴더에 있는 모든 파일이다. 대소문자는 파일 시스템처럼 본다.
    private readonly Lazy<HashSet<string>> files;

    // 목록을 만들다가 링크를 건너뛰었는지다.
    private volatile bool linked;

    private readonly Task preload;

    private PolicySources(string root)
    {
        this.root = root;
        files = new(() => PolicyChecks.OwnedFiles(root).ToHashSet(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal));
        preload = Task.Run(Preload);
    }

    /// <summary>
    /// root 아래의 파일 목록과 내용을 Dispose할 때까지 기억한다. 그동안 저장소를 고치면 검사는 옛 내용을 볼 수 있다. 프로세스에서 한 번에 하나만 켠다.
    /// </summary>
    /// <param name="root">저장소 루트. 그 밖의 경로는 기억하지 않는다.</param>
    /// <returns>Dispose하면 끄는 객체.</returns>
    /// <exception cref="InvalidOperationException">이미 켜져 있다.</exception>
    public static PolicySources Share(string root)
    {
        if (shared is not null)
        {
            throw new InvalidOperationException("Policy sources are already shared");
        }

        return shared = new PolicySources(Path.GetFullPath(root));
    }

    public void Dispose()
    {
        shared = null;
        preload.Wait();
    }

    /// <summary><c>File.ReadAllText(path, 엄격한 UTF-8)</c>와 같은 결과다.</summary>
    internal static string ReadText(string path)
    {
        using StreamReader reader = Open(path);
        return reader.ReadToEnd();
    }

    /// <summary><c>File.ReadLines(path, 엄격한 UTF-8)</c>와 같은 결과다.</summary>
    internal static IEnumerable<string> ReadLines(string path)
    {
        using StreamReader reader = Open(path);
        while (reader.ReadLine() is string line)
        {
            yield return line;
        }
    }

    /// <summary>scanRoot의 목록을 지금 나눠 쓰고 있는지다.</summary>
    /// <param name="scanRoot">저장소 루트.</param>
    internal static bool Shares(string scanRoot) => shared is PolicySources sources && Path.GetFullPath(scanRoot) == sources.root;

    /// <summary>scanRoot에서 만든 목록을 기억한다. 켜져 있지 않거나 다른 루트면 매번 create를 부른다.</summary>
    /// <param name="scanRoot">목록을 만드는 루트.</param>
    /// <param name="key">목록의 종류와 폴더를 함께 적은 이름.</param>
    /// <param name="create">목록을 만드는 일.</param>
    internal static IReadOnlyList<string> List(string scanRoot, string key, Func<IReadOnlyList<string>> create) =>
        shared is PolicySources sources && Path.GetFullPath(scanRoot) == sources.root
            ? sources.lists.GetOrAdd(key, _ => new(create)).Value
            : create();

    /// <summary>
    /// 저장소 규칙을 한 플랫폼과 구성으로 평가한다. 켜져 있으면 같은 평가를 한 번만 한다. 결과는 여러 검사가 함께 쓰므로 바꾸지 않는다.
    /// </summary>
    /// <param name="scanRoot">저장소 루트.</param>
    /// <param name="assembly">규칙 어셈블리의 경로.</param>
    /// <param name="platform">평가할 플랫폼.</param>
    /// <param name="architecture">평가할 아키텍처.</param>
    /// <param name="configuration">평가할 구성.</param>
    /// <exception cref="ArgumentException">규칙 평가 실패(<see cref="RuleLoader.LoadAll"/>).</exception>
    internal static LoadedRuleSet Rules(string scanRoot, string assembly, NativePlatform platform, NativeArchitecture architecture, NativeConfiguration configuration)
    {
        var context = new BuildContext(scanRoot, Path.Combine(scanRoot, "out", "policy"), platform, architecture, configuration);
        return shared is PolicySources sources && Path.GetFullPath(scanRoot) == sources.root
            ? sources.rules.GetOrAdd((Path.GetFullPath(assembly), platform, architecture, configuration),
                key => new(() => RuleLoader.LoadAll(key.Assembly, context with { Snapshot = sources.tree }))).Value
            : RuleLoader.LoadAll(assembly, context);
    }

    /// <summary>
    /// <c>File.Exists(path)</c>와 같은 답이다. 켜져 있으면 읽어 둔 목록에서 찾는다. include 찾기는 없는 경로를 수십만 번 물어서, 디스크에 물으면
    /// 그 대기가 검사 시간의 대부분이 된다.
    /// </summary>
    /// <param name="path">정규화한 절대 경로.</param>
    internal static bool FileExists(string path)
    {
        if (shared is not PolicySources sources)
        {
            return File.Exists(path);
        }

        if (sources.files.Value.Contains(path))
        {
            return true;
        }

        // 목록에 없어도 링크 너머나 훑지 않은 폴더의 파일일 수 있다. Windows 밖에서는 대소문자를 무시하는 파일 시스템인지 모르므로 디스크에 묻는다.
        bool listed = OperatingSystem.IsWindows() && !sources.linked && PolicyChecks.IsListed(sources.root, path);
        return !listed && File.Exists(path);
    }

    /// <summary>scanRoot의 목록을 만들다가 링크를 건너뛰었음을 적는다.</summary>
    /// <param name="scanRoot">목록을 만드는 루트.</param>
    internal static void SkippedLink(string scanRoot)
    {
        if (shared is PolicySources sources && Path.GetFullPath(scanRoot) == sources.root)
        {
            sources.linked = true;
        }
    }

    private static StreamReader Open(string path)
    {
        if (shared is PolicySources sources && Path.GetFullPath(path) is string full && full.StartsWith(sources.root + Path.DirectorySeparatorChar, StringComparison.Ordinal))
        {
            return new(new MemoryStream(sources.Content(full), writable: false), StrictUtf8);
        }

        return new(path, StrictUtf8);
    }

    private byte[] Content(string path) => contents.GetOrAdd(path, key => new(() => File.ReadAllBytes(key))).Value;

    // 검사가 하나씩 열기 전에 나란히 읽어 둔다. 여기서 난 오류는 버린다 — 그 파일이 필요한 검사가 같은 오류를 만나 보고한다.
    private void Preload()
    {
        try
        {
            IReadOnlyList<string> sources = PolicyChecks.NativeSources(root);
            ParallelReads.For(sources.Count, index =>
            {
                try
                {
                    Content(sources[index]);
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                {
                }
            });
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
        }
    }
}
