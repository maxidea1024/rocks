using System.Globalization;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 공유 컴파일 결과 저장소의 자리와 한도다(Docs/Design/BuildReuse 3.2절). 빌드 CLI가 <see cref="FromEnvironment"/>로 만들어
/// <see cref="NativeBuildRequest.CompileStore"/>에 넣는다. 사용 예:
/// <code>
/// request = request with { CompileStore = CompileStoreSettings.FromEnvironment(root, option: null) };
/// </code>
/// </summary>
/// <param name="Directory">저장소 폴더(절대 경로). 없으면 만든다.</param>
/// <param name="Mode">쓰는 방식.</param>
public sealed record CompileStoreSettings(string Directory, CompileStoreMode Mode)
{
    public const string ModeVariable = "ROCKS_COMPILE_STORE";

    public const string DirectoryVariable = "ROCKS_COMPILE_STORE_DIR";

    public const string MaximumVariable = "ROCKS_COMPILE_STORE_MAX_GB";

    public const string MinimumFreeVariable = "ROCKS_COMPILE_STORE_MIN_FREE_GB";

    private const long Gibibyte = 1L << 30;

    private const int DefaultMaximumGibibytes = 100;

    private const int DefaultMinimumFreeGibibytes = 200;

    // 작은 드라이브에서는 200 GiB를 남기면 저장소를 쓸 수 없다. 드라이브 크기의 이만큼만 남긴다.
    private const int DefaultMinimumFreeDivisor = 5;

    /// <summary>저장소가 차지할 수 있는 크기(byte)다. 넘으면 오래 쓰지 않은 것부터 지운다.</summary>
    public long MaximumBytes { get; init; } = DefaultMaximumGibibytes * Gibibyte;

    /// <summary>
    /// 저장소가 있는 드라이브에 남길 빈 공간(byte)이다. 이보다 적으면 새 결과를 넣지 않는다. 있는 것은 계속 받는다. null이면 200 GiB와 드라이브 크기의 5분의 1
    /// 가운데 작은 쪽이다.
    /// </summary>
    public long? MinimumFreeBytes { get; init; }

    /// <summary>드라이브의 빈 공간을 재는 함수다(시험이 주입한다).</summary>
    internal Func<string, StoreSpace?> Space { get; init; } = StoreSpace.Of;

    /// <summary>이보다 오래 쓰지 않은 것은 크기와 무관하게 지운다.</summary>
    public TimeSpan Retention { get; init; } = TimeSpan.FromDays(14);

    /// <summary>사용 시각과 정리에 쓰는 시계다(시험이 주입한다).</summary>
    public TimeProvider Clock { get; init; } = TimeProvider.System;

    /// <summary>환경 변수의 설정이다. 껐으면 null이다.</summary>
    /// <param name="root">작업 사본 루트.</param>
    /// <param name="option">명령 옵션 <c>--compile-store</c>의 값. 있으면 환경 변수의 방식을 대신한다.</param>
    /// <exception cref="ArgumentException">값이 잘못됐다.</exception>
    public static CompileStoreSettings? FromEnvironment(string root, string? option)
    {
        string source = option is null ? ModeVariable : "--compile-store";
        CompileStoreMode mode = (option ?? Environment.GetEnvironmentVariable(ModeVariable)) switch
        {
            null or "" or "off" => CompileStoreMode.Off,
            "read" => CompileStoreMode.Read,
            "on" => CompileStoreMode.On,
            "verify" => CompileStoreMode.Verify,
            string value => throw new ArgumentException($"{source} must be on, read, verify or off (got '{value}').")
        };
        if (mode == CompileStoreMode.Off)
        {
            return null;
        }

        long maximum = Gibibytes(MaximumVariable, 1) ?? DefaultMaximumGibibytes * Gibibyte;
        long? minimumFree = Gibibytes(MinimumFreeVariable, 0);
        string directory = Environment.GetEnvironmentVariable(DirectoryVariable) is { Length: > 0 } chosen ? chosen : DefaultDirectory(root);
        if (!Path.IsPathFullyQualified(directory))
        {
            throw new ArgumentException($"{DirectoryVariable} must be an absolute path (got '{directory}').");
        }

        return new(DirectoryPath.Full(directory), mode) { MaximumBytes = maximum, MinimumFreeBytes = minimumFree };
    }

    /// <summary>
    /// 저장소를 비운다(Docs/Design/BuildReuse 3.6.3절). 지운 byte 수와, 쓰는 중이라 지우지 못한 파일 수다. 다른 프로세스가 정리 중이면 아무것도 지우지 않고 null이다.
    /// </summary>
    public (long Freed, int Left)? Clear() => new StoreCollector(new StoreLayout(Directory), this).Clear();

    /// <summary>새 결과를 넣을 만큼 드라이브에 빈 공간이 있는가다. 잴 수 없으면 넣는다(쓰기가 실패하면 그때 그만둔다).</summary>
    internal bool HasRoom() => Space(Directory) is not StoreSpace space ||
        space.Free >= (MinimumFreeBytes ?? Math.Min(DefaultMinimumFreeGibibytes * Gibibyte, space.Total / DefaultMinimumFreeDivisor));

    private static long? Gibibytes(string variable, int minimum)
    {
        const int Maximum = 4096;
        if (Environment.GetEnvironmentVariable(variable) is not { Length: > 0 } text)
        {
            return null;
        }

        return long.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out long value) && value >= minimum && value <= Maximum ? value * Gibibyte
            : throw new ArgumentException($"{variable} must be a whole number of GiB from {minimum} to {Maximum} (got '{text}').");
    }

    /// <summary>
    /// 기본 자리다: git worktree가 모두 함께 쓰는 메인 작업 사본의 <c>out/CompileStore</c>. 작업 사본과 같은 드라이브에 있고, git이 무시하는
    /// 폴더다. 메인 작업 사본을 찾지 못하면 사용자의 로컬 데이터 폴더다.
    /// </summary>
    internal static string DefaultDirectory(string root) => MainWorkspace(root) is string main
        ? Path.Combine(main, "out", "CompileStore")
        : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Rocks", "out", "CompileStore");

    // .git이 폴더면 메인 작업 사본이다. 파일이면(worktree) "gitdir: <메인>/.git/worktrees/<이름>"이고 그 폴더의 commondir가 메인의 .git을 가리킨다.
    private static string? MainWorkspace(string root)
    {
        const string Prefix = "gitdir:";
        try
        {
            string git = Path.Combine(root, ".git");
            if (PathProbe.IsDirectory(git))
            {
                return root;
            }

            if (!PathProbe.IsFile(git) || File.ReadAllText(git).Trim() is not { } text || !text.StartsWith(Prefix, StringComparison.Ordinal))
            {
                return null;
            }

            string own = Path.GetFullPath(text[Prefix.Length..].Trim(), root);
            string common = Path.Combine(own, "commondir");
            string shared = PathProbe.IsFile(common) ? Path.GetFullPath(File.ReadAllText(common).Trim(), own) : own;
            return Path.GetFileName(Path.TrimEndingDirectorySeparator(shared)) == ".git" ? Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(shared)) : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return null;
        }
    }
}
