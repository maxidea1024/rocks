using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 작업 파일 집합이다(Docs/Design/UnityBuildPch.ko.md 7.1절). 편집 중인 소스를 유니티 묶음에서 빼서 단독 번역 단위로 돌리는 데 쓴다 —
/// 그 파일을 고칠 때 묶음 전체가 아니라 그 파일만 다시 컴파일된다. git으로만 판별한다: 작업 사본 루트에서
/// <c>git --no-optional-locks status --porcelain=v1 -z --untracked-files=all</c>을 한 번 실행하고, 상태 두 열(X·Y) 중 하나라도 공백이
/// 아닌 항목(수정 <c>M</c>, 추가 <c>A</c>, 형식 변경 <c>T</c>, 충돌 <c>U</c>, 미추적 <c>??</c>, 이름 변경 <c>R</c>·복사 <c>C</c>의 새 경로)을
/// 작업 파일로 본다. 결과가 나올 때까지 기다리고(시간으로 포기하지 않는다 — 같은 입력에서 다른 묶음 구성이 나오지 않게), git이
/// 실패하면 빌드 오류다. git 작업 사본이 아닌 트리는 빈 집합이다.
/// </summary>
public static class SourceWorkingSet
{
    // ProcessRunner는 유한한 제한만 받는다. 받는 가장 긴 값(약 49일)을 넘겨 사실상 제한 없이 기다린다.
    private static readonly TimeSpan NoTimeout = TimeSpan.FromMilliseconds(uint.MaxValue - 2);

    /// <summary>
    /// <c>status --porcelain=v1 -z</c> 출력에서 작업 파일의 경로(작업 사본 루트 기준, <c>/</c> 구분)를 순서대로 돌려준다. 항목은
    /// <c>XY 경로 NUL</c>이고 이름 변경·복사는 <c>XY 새경로 NUL 원래경로 NUL</c>이다(원래 경로는 작업 파일이 아니다).
    /// </summary>
    /// <exception cref="InvalidDataException">형식이 맞지 않는다.</exception>
    public static IReadOnlyList<string> ParsePorcelain(string output) =>
        [.. GitStatus.Parse(output).Where(entry => entry.Staged != ' ' || entry.Unstaged != ' ').Select(entry => entry.Path)];

    /// <summary>
    /// directory가 속한 git 작업 사본의 작업 파일을 정규 절대 경로 집합으로 돌려준다. 작업 사본이 아니면 빈 집합이고 notice로 한 번
    /// 알린다. git이 없거나 status가 실패하면 <see cref="InvalidOperationException"/>이다. status가 있으면 그 작업 사본에서 방금 받은
    /// <c>status --porcelain=v1 -z --untracked-files=all</c> 출력으로 보고 status를 다시 부르지 않는다.
    /// </summary>
    public static async Task<IReadOnlySet<string>> QueryAsync(string directory, IReadOnlyDictionary<string, string?>? environment,
        CancellationToken cancellationToken, Action<string>? notice = null, string? status = null)
    {
        var files = new HashSet<string>(NativeToolchains.PathComparer);
        ProcessResult top;
        try
        {
            top = await ProcessRunner.RunAsync(new("git", ["-C", directory, "rev-parse", "--show-cdup"], directory, environment, Timeout: NoTimeout),
                cancellationToken);
        }
        catch (Exception error) when (error is System.ComponentModel.Win32Exception or FileNotFoundException)
        {
            throw new InvalidOperationException("Cannot run git to find the working files (pass --adaptive off to build without it): " + error.Message, error);
        }

        if (top.ExitCode != 0)
        {
            (notice ?? Console.WriteLine)($"Adaptive unity: {directory} is not a git working copy; no source is separated from its batch.");
            return files;
        }

        // 작업 사본 루트는 directory에서 올라갈 상대 경로(--show-cdup, 루트면 빈 줄)로 정한다. --show-toplevel은 symlink·junction을
        // 푼 실제 경로를 돌려주므로(macOS 임시 폴더 /var → /private/var, Windows junction) 빌드가 쓰는 철자의 소스 경로와 맞지 않아
        // 어떤 파일도 작업 파일로 잡히지 않는다. directory 기준으로 만들면 소스와 같은 철자다.
        string up = top.StdOut.Trim();
        string root = Path.GetFullPath(up.Length == 0 ? "." : up, Path.GetFullPath(directory));
        if (status is null)
        {
            ProcessResult result = await ProcessRunner.RunAsync(new("git",
                ["--no-optional-locks", "-C", root, "status", "--porcelain=v1", "-z", "--untracked-files=all"], directory, environment, Timeout: NoTimeout),
                cancellationToken);
            if (result.ExitCode != 0)
            {
                throw new InvalidOperationException($"git status failed in {root} (exit code {result.ExitCode}); the working files are unknown. " +
                    "Fix the repository state or pass --adaptive off.\n" + result.StdErr);
            }

            status = result.StdOut;
        }

        foreach (string relative in ParsePorcelain(status))
        {
            files.Add(Path.GetFullPath(relative, root));
        }

        return files;
    }

    /// <summary>
    /// directory가 속한 작업 사본에서 revision과 갈라진 커밋 뒤로 바뀐 파일이다(정규 절대 경로): 그 뒤의 커밋이 더하거나 고치거나 지운 것과 아직 커밋하지 않은 것.
    /// revision 쪽에만 있는 변경은 들지 않는다. Since는 갈라진 커밋의 해시다.
    /// </summary>
    /// <exception cref="InvalidOperationException">git이 없거나, 작업 사본이 아니거나, revision을 모른다.</exception>
    public static async Task<(string Since, IReadOnlySet<string> Files)> ChangedSinceAsync(string directory, string revision,
        IReadOnlyDictionary<string, string?>? environment, CancellationToken cancellationToken)
    {
        async Task<string> Git(params string[] arguments)
        {
            ProcessResult result;
            try
            {
                result = await ProcessRunner.RunAsync(new("git", ["--no-optional-locks", "-C", directory, .. arguments], directory, environment, Timeout: NoTimeout),
                    cancellationToken);
            }
            catch (Exception error) when (error is System.ComponentModel.Win32Exception or FileNotFoundException)
            {
                throw new InvalidOperationException($"Cannot run git to find the files changed since '{revision}': {error.Message}", error);
            }

            return result.ExitCode == 0 ? result.StdOut
                : throw new InvalidOperationException($"Cannot find the files changed since '{revision}' in {directory}: git {arguments[0]} failed (exit code {result.ExitCode}).\n" + result.StdErr);
        }

        // 이름이 '-'로 시작하는 값은 git 옵션이 된다.
        if (revision.Length == 0 || revision[0] == '-')
        {
            throw new InvalidOperationException($"'{revision}' is not a git revision.");
        }

        string since = (await Git("merge-base", revision, "HEAD")).Trim();
        // --relative 없이 부른 diff의 경로는 작업 사본 루트 기준이다. --no-renames라 옮긴 파일은 옛 경로와 새 경로가 모두 나온다.
        string changed = await Git("diff", "--name-only", "-z", "--no-renames", since, "HEAD", "--");
        string root = Path.GetFullPath((await Git("rev-parse", "--show-cdup")).Trim() is { Length: > 0 } up ? up : ".", Path.GetFullPath(directory));
        var files = new HashSet<string>(await QueryAsync(directory, environment, cancellationToken), NativeToolchains.PathComparer);
        files.UnionWith(changed.Split('\0', StringSplitOptions.RemoveEmptyEntries).Select(path => Path.GetFullPath(path, root)));
        return (since, files);
    }

    /// <summary>
    /// 작업 파일에서 빌드 출력(output 자신과 그 아래)을 뺀 집합이다. 출력은 편집하는 소스가 아니다. git이 무시하지 않는 폴더에 출력을 두면 메타 단계가
    /// 만든 헤더가 작업 파일로 잡히는데, 그러면 status를 부른 때가 생성 앞인지 뒤인지에 따라 묶음 구성이 달라진다.
    /// </summary>
    public static IReadOnlySet<string> WithoutOutputs(IReadOnlySet<string> files, string output) =>
        files.Where(file => !DirectoryPath.IsAtOrUnder(file, output)).ToHashSet(NativeToolchains.PathComparer);
}
