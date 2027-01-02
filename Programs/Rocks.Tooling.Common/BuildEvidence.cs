using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Enumeration;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Common;

/// <summary>생성물/캐시를 제외한 저장소 입력의 content snapshot이다. Git 상태와 별도로 비교한다.</summary>
public sealed record SourceSnapshot(string Algorithm, string Digest, int FileCount)
{
    // 소스 snapshot에서 빼는 실행 산출물 폴더(저장소 루트 기준, .gitignore와 같은 목록)다.
    public static readonly string[] RunOutputDirectories =
    [
        "Saved", "Intermediate", "Engine/Saved", "Engine/Intermediate", "Programs/Sandbox/TestContent/Saved",
        "Programs/Sandbox/TestContent/Intermediate", "Programs/Sandbox/TestContentClearCoatNormal/Saved",
        "Programs/Sandbox/TestContentClearCoatNormal/Intermediate",
        "Programs/Sandbox/TestContentForwardSsr/Saved", "Programs/Sandbox/TestContentForwardSsr/Intermediate",
        "Programs/Sandbox/TestContentLayered/Saved", "Programs/Sandbox/TestContentLayered/Intermediate",
        "Programs/Sandbox/TestContentTerrain/Saved", "Programs/Sandbox/TestContentTerrain/Intermediate",
        "Programs/Sandbox/TestContentSponza/Saved", "Programs/Sandbox/TestContentSponza/Intermediate",
        "Programs/Sandbox/SkyCarrierContent/Saved", "Programs/Sandbox/SkyCarrierContent/Intermediate",
        "Programs/UiDemo/GalleryContent/Saved",
        "Programs/UiDemo/GalleryContent/Intermediate"
    ];

    // 내용을 모두 세는 최상위 폴더다.
    private static readonly string[] SourceDirectories = ["Core", "Engine", "Programs", "Build", "Templates", ".github"];

    /// <summary>
    /// 스캔하던 폴더가 사라져서 난 오류인지다. Windows는 지우는 중인 폴더를 열면 접근 거부를 준다. 폴더가 남아 있으면 진짜 오류이므로 false다.
    /// </summary>
    public static bool VanishedDuringScan(Exception error, string directory) =>
        error is (DirectoryNotFoundException or UnauthorizedAccessException) && !Directory.Exists(directory);

    /// <summary>저장소 입력의 snapshot을 찍는다. phase가 있으면 안쪽 구간이 끝날 때마다 그 이름(files·hashes)으로 부른다.</summary>
    public static SourceSnapshot Capture(string root, Action<string>? phase = null)
    {
        root = Path.GetFullPath(root);
        if (!Directory.Exists(root))
        {
            throw new DirectoryNotFoundException(root);
        }

        // 디렉터리 열거가 주는 속성·크기·수정 시각을 그대로 쓴다 — 항목마다 GetAttributes·FileInfo를 부르면 저장소 전체(파일 약 1.6만 개)를
        // 빌드 시작·끝마다 두 번씩 stat했다(Docs/Design/BuildReuse 9.4절). stamp는 FileInfo의 크기·UTC 수정 시각과 같은 값이다.
        ConcurrentQueue<(string Path, FileStamp? Stamp)> sources = [];
        ParallelReads.Walk(SourceDirectories.Select(directory => Path.Combine(root, directory)).Where(Directory.Exists), Visit);
        List<(string Path, FileStamp? Stamp)> named = [];
        foreach (string name in new[] { ".clang-format", ".editorconfig",
            "global.json", "NuGet.Config", "NuGet.config", "Rocks.slnx", "Rocks.proj", "Directory.Build.props", "Directory.Build.targets", "Directory.Build.rsp" })
        {
            if (File.Exists(Path.Combine(root, name)))
            {
                named.Add((Path.Combine(root, name), SnapshotStamp(Path.Combine(root, name))));
            }
        }

        // 일반 소스 목록 밖의 프로젝트 하위 디렉터리에 둔 identity 명세도 감시한다.
        ConcurrentQueue<(string Path, FileStamp? Stamp)> identities = [];
        ParallelReads.Walk([root], VisitIdentities);
        (string Path, FileStamp? Stamp)[] files = sources.Concat(named).Concat(identities)
            .DistinctBy(file => file.Path, OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
            .OrderBy(file => Relative(file.Path), StringComparer.Ordinal).ToArray();
        phase?.Invoke("files");
        // 파일 내용 해시는 정체(크기·수정 시각)가 같으면 기억한 값이다(FileHashCache.SourceSnapshots — 빌드마다 저장소 전체를 다시 읽던 비용).
        FileHashCache.SourceSnapshots.Attach(Path.Combine(root, "out", ".rocks-source-hashes.json"));
        string[] hashes = new string[files.Length];
        ParallelReads.For(files.Length, index =>
        {
            (string path, FileStamp? listed) = files[index];
            hashes[index] = listed is FileStamp stamp
                ? FileHashCache.SourceSnapshots.Get(path, stamp, Sha256Hex, SnapshotStamp) : Sha256Hex(path);
        });
        // digest는 읽은 순서가 아니라 정렬한 경로 순서로 만든다.
        using IncrementalHash digest = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        for (int index = 0; index < files.Length; index++)
        {
            digest.AppendData(Encoding.UTF8.GetBytes(Relative(files[index].Path) + "\0"));
            digest.AppendData(Convert.FromHexString(hashes[index]));
        }

        phase?.Invoke("hashes");
        return new("sha256(path-NUL-sha256(file))", Convert.ToHexStringLower(digest.GetHashAndReset()), files.Length);

        List<string> VisitIdentities(string directory)
        {
            // 시험이 루트 아래 만든 임시 폴더(rocks-asset-database-* 등)는 목록을 읽은 뒤 지워질 수 있다. 없는 폴더에는
            // 명세도 없으므로 빼고 이어 간다. 폴더가 남아 있는데 난 오류는 그대로 던진다.
            bool isRoot = directory == root;
            try
            {
                return ListIdentities(directory, isRoot);
            }
            catch (Exception error) when (!isRoot && VanishedDuringScan(error, directory))
            {
                return [];
            }
        }

        List<string> ListIdentities(string directory, bool isRoot)
        {
            List<string> directories = [];
            List<(string, FileStamp?)> manifests = [];
            foreach ((string entry, FileAttributes attributes, FileStamp stamp) in Entries(directory))
            {
                bool isDirectory = (attributes & FileAttributes.Directory) != 0;
                string name = Path.GetFileName(entry);
                // 루트 아래에 둔 다른 작업 사본(.claude/worktrees의 worktree 등)은 이 저장소의 입력이 아니다.
                if (name == ".git" && !isRoot)
                {
                    return [];
                }

                if ((attributes & FileAttributes.ReparsePoint) != 0)
                {
                    if (!isDirectory && name.EndsWith(".rocksids.json", StringComparison.Ordinal))
                    {
                        throw new InvalidDataException("Source snapshot does not follow linked identity manifests: " + entry);
                    }

                    continue;
                }

                if (isDirectory)
                {
                    if (name is ".git" or "out" or "bin" or "obj" or "__pycache__")
                    {
                        continue;
                    }

                    // 앞에서 모두 센 폴더는 다시 훑지 않는다.
                    if ((isRoot && SourceDirectories.Contains(name)) || IsRunOutput(Relative(entry)))
                    {
                        continue;
                    }

                    directories.Add(entry);
                }
                else if (name.EndsWith(".rocksids.json", StringComparison.Ordinal))
                {
                    manifests.Add((entry, stamp));
                }
            }

            foreach ((string, FileStamp?) manifest in manifests)
            {
                identities.Enqueue(manifest);
            }

            return directories;
        }

        string Relative(string path) => Path.GetRelativePath(root, path).Replace('\\', '/');

        static string Sha256Hex(string path)
        {
            using FileStream input = File.OpenRead(path);
            return Convert.ToHexStringLower(SHA256.HashData(input));
        }

        static FileStamp? SnapshotStamp(string path)
        {
            var info = new FileInfo(path);
            return info.Exists ? new FileStamp(info.Length, info.LastWriteTimeUtc.Ticks, "") : null;
        }

        // directory 바로 아래 항목(전체 경로, 속성, 파일이면 SnapshotStamp와 같은 stamp)이다. 숨김·시스템 항목도 센다
        // (Directory.EnumerateFileSystemEntries와 같은 범위). 링크는 따라가지 않는다 — 속성은 링크 자신의 것이다.
        static IEnumerable<(string Path, FileAttributes Attributes, FileStamp Stamp)> Entries(string directory) =>
            new FileSystemEnumerable<(string, FileAttributes, FileStamp)>(directory,
                (ref FileSystemEntry entry) => (entry.ToFullPath(), entry.Attributes, new FileStamp(entry.Length, entry.LastWriteTimeUtc.UtcTicks, "")),
                new EnumerationOptions { AttributesToSkip = 0, IgnoreInaccessible = false, RecurseSubdirectories = false });

        // 실행 산출물 폴더다(.gitignore와 같은 고정 경로 — 너겟 캐시·쿠킹 출력·셰이더 심볼·시작 화면 보정 프로필,
        // Docs/Design/SplashScreen 8.2절). 빌드 중에 엔진 프로그램이 거기에 써도 소스 변경이 아니다. 고정 경로만 빼므로 같은 이름의
        // 소스 폴더(예: Public/Engine/Saved)는 그대로 센다.
        static bool IsRunOutput(string relative) =>
            RunOutputDirectories.Any(directory => relative == directory || relative.StartsWith(directory + "/", StringComparison.Ordinal));

        List<string> Visit(string directory)
        {
            List<string> directories = [];
            foreach ((string entry, FileAttributes attributes, FileStamp stamp) in Entries(directory))
            {
                string relative = Relative(entry);
                string[] parts = relative.Split('/');
                if (parts.Any(part => part is "bin" or "obj" or "__pycache__") ||
                    (parts.Length >= 2 && parts[0] == "Build" && parts[1] is "Artifacts" or "Cache") || IsRunOutput(relative))
                {
                    continue;
                }

                if ((attributes & FileAttributes.ReparsePoint) != 0)
                {
                    throw new InvalidDataException("Source snapshot does not follow linked inputs: " + relative);
                }

                if ((attributes & FileAttributes.Directory) != 0)
                {
                    directories.Add(entry);
                }
                else
                {
                    sources.Enqueue((entry, stamp));
                }
            }

            return directories;
        }
    }
}

public sealed record GitSnapshot(string? Head, bool? Dirty, IReadOnlyList<string> DirtyEntries,
    string? HeadError = null, string? StatusError = null);

/// <summary>
/// 한 순간에 찍은 저장소 소스와 git 상태다. GitStatus는 <c>git status --porcelain=v1 -z --untracked-files=all</c>의 출력이고, 받지 못했으면 null이다.
/// Root는 찍은 저장소의 전체 경로다.
/// </summary>
public sealed record EvidenceSnapshot(string Root, SourceSnapshot Source, GitSnapshot Git, string? GitStatus);

/// <summary>
/// 한 프로세스에서 이어 도는 빌드들의 snapshot이다(선행 타깃 — Docs/Design/BuildReuse 9.12절). 다음 빌드도 소스는 시작에 직접 훑는다. 그 소스와
/// HEAD가 앞 빌드의 것과 같을 때만 앞 빌드의 git 상태를 쓰고 <c>git status</c>를 부르지 않는다. 끝에도 도중에 바뀐 것이 없으면 부르지 않는다.
/// </summary>
public sealed class EvidenceSnapshotChain
{
    /// <summary>바로 앞 빌드의 snapshot이다. null이면 다음 빌드가 git 상태를 직접 묻는다.</summary>
    public EvidenceSnapshot? Latest { get; set; }
}

public sealed record EvidenceStep(string Name, IReadOnlyList<string> Command, int ExitCode,
    long DurationNs, string Status, bool Tests, string? Error = null);

public sealed class BuildEvidenceDocument
{
    public int Schema { get; init; } = 2;

    public required string Preset { get; init; }

    public required string Platform { get; init; }

    public required string Architecture { get; set; }

    public ulong Seed { get; set; } = 7351;

    public long StartedUnixNs { get; init; }

    public long FinishedUnixNs { get; set; }

    public required SourceSnapshot SourceBefore { get; init; }

    // gitBefore가 바로 앞에 돈 빌드에서 받은 것이다(EvidenceSnapshotChain).
    public bool GitBeforeFromPreviousBuild { get; init; }

    public SourceSnapshot? SourceAfter { get; set; }

    public required GitSnapshot GitBefore { get; init; }

    public GitSnapshot? GitAfter { get; set; }

    // gitAfter가 이 빌드의 시작에 쓴 gitBefore 그대로다. 이어 도는 빌드에서 소스와 HEAD가 바뀌지 않았을 때다(EvidenceSnapshotChain).
    public bool GitAfterFromStart { get; set; }

    public List<EvidenceStep> Steps { get; } = [];

    public string? Configuration { get; set; }

    public string? Target { get; set; }

    public string? Sanitizer { get; set; }

    public string? Compiler { get; set; }

    public string? CompilerVersion { get; set; }

    // 컴파일러가 검증한 도구 모음 목록(Build/Toolchain.json)에 있는지다(빌드 CLI가 채운다 — Docs/Design/ClangVersionSupport.ko.md 6.2절).
    public bool? ToolchainVerified { get; set; }

    // Windows에서 고른 MSVC STL이 요구하는 최소 Clang 확인 결과다("requires Clang 22" 또는 "not checked: 이유" — 6.2절).
    public string? StlClangCheck { get; set; }

    public bool SourceStableDuringRun { get; set; }

    public string Status { get; set; } = "NOT RUN";

    public string TestsStatus { get; set; } = "NOT RUN";

    public string? Error { get; set; }

    public string? RunnerReport { get; set; }

    public bool RunnerReportCurrent { get; set; }

    public string? RunnerReportSha256 { get; set; }

    public string? RunnerReportError { get; set; }
}

/// <summary>
/// 순차 호출하는 한 build/test 실행의 증거다. 네이티브 엔진의 병렬 작업은 종료 후 RecordStep으로
/// 실제 결과를 전달한다. 실패 step과 source 변경은 caller가 error를 생략해도 성공으로 기록하지 않는다.
/// 전체 환경 변수나 자격 증명은 보고서에 기록하지 않는다.
/// </summary>
public sealed class BuildEvidence
{
    private readonly string root;
    private readonly IReadOnlyDictionary<string, string?>? environment;
    private readonly BuildEvidenceDocument document;
    private readonly EvidenceSnapshotChain? chain;
    private string? runnerReport;
    private long testsStartedUnixNs;
    private bool finished;
    // 상태를 받지 못해도 빌드는 계속한다(증거에 까닭을 남긴다). 그래서 오래 기다리지 않는다.
    private static readonly TimeSpan GitTimeout = TimeSpan.FromSeconds(30);
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };

    private BuildEvidence(string root, string preset, IReadOnlyDictionary<string, string?>? environment,
        EvidenceSnapshot start, bool gitReused, EvidenceSnapshotChain? chain)
    {
        AtStart = start;
        this.chain = chain;
        this.root = root;
        this.environment = environment;
        OutputDirectory = Path.Combine(root, "out", preset);
        document = new()
        {
            Preset = preset,
            Platform = OperatingSystem.IsWindows() ? "Windows" :
            OperatingSystem.IsMacOS() ? "Darwin" : OperatingSystem.IsLinux() ? "Linux" : "Unknown",
            Architecture = System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture.ToString(),
            StartedUnixNs = UnixNanoseconds(DateTime.UtcNow),
            SourceBefore = start.Source,
            GitBefore = start.Git,
            GitBeforeFromPreviousBuild = gitReused
        };
    }

    public string OutputDirectory { get; }

    /// <summary>실행을 시작할 때의 소스와 git 상태다.</summary>
    public EvidenceSnapshot AtStart { get; }

    /// <summary>실행을 시작할 때 찍은 저장소 소스 snapshot이다(여러 빌드가 같은 입력으로 돌았는지 비교한다 — 다중 구성 SDK 내보내기).</summary>
    public SourceSnapshot SourceBefore => document.SourceBefore;

    /// <summary>
    /// 실행을 시작할 때 받은 <c>git status --porcelain=v1 -z --untracked-files=all</c> 출력이다. 받지 못했으면(git 작업 사본이 아님, 제한 시간 등)
    /// null이다. 같은 실행이 작업 파일을 구할 때 git을 다시 부르지 않게 한다.
    /// </summary>
    public string? GitStatusAtStart => AtStart.GitStatus;

    /// <summary>있으면 <see cref="FinishAsync"/>가 구간별 시간을 한 줄로 알린다(<see cref="BuildPhases.Summary"/>).</summary>
    public BuildPhases? Phases { get; set; }

    public string EvidencePath => Path.Combine(OutputDirectory, "build-evidence.json");

    // phases가 있으면 소스 snapshot의 안쪽 구간(prepare.source-snapshot.*)을 거기에 적는다. chain이 있으면 소스와 HEAD가 앞 빌드의 것과 같을 때
    // 그 git 상태를 쓰고, FinishAsync가 끝의 것을 chain에 남긴다.
    public static async Task<BuildEvidence> StartAsync(string root, string preset,
        IReadOnlyDictionary<string, string?>? environment = null, CancellationToken cancellationToken = default, BuildPhases? phases = null,
        EvidenceSnapshotChain? chain = null)
    {
        if (string.IsNullOrEmpty(preset) || Path.IsPathRooted(preset) ||
            preset.Replace('\\', '/').Split('/').Any(part => part is "" or "." or ".." ||
                part.Any(character => !(char.IsAsciiLetterOrDigit(character) || character is '-' or '_' or '.'))))
        {
            throw new ArgumentException("Preset must be a safe path relative to root/out", nameof(preset));
        }

        preset = preset.Replace('\\', '/');
        root = Path.GetFullPath(root);
        if (!Directory.Exists(root))
        {
            throw new DirectoryNotFoundException(root);
        }

        EvidenceSnapshot? previous = chain?.Latest;
        if (previous is not null && !string.Equals(previous.Root, root, StringComparison.Ordinal))
        {
            throw new ArgumentException($"The previous snapshot is of {previous.Root}, not {root}", nameof(chain));
        }

        // 이 빌드가 끝의 것을 찍기 전에 멈추면 그다음 빌드가 옛것을 쓰지 않게 한다.
        if (chain is not null)
        {
            chain.Latest = null;
        }

        // 입력 읽기 자체가 실패하거나 프로세스가 종료되어도 직전 PASS가 남으면 안 된다.
        // out은 입력 스냅샷에서 제외되므로 먼저 증거를 게시해도 소스에는 영향을 주지 않는다.
        string output = Path.Combine(root, "out", preset);
        Directory.CreateDirectory(output);
        long started = UnixNanoseconds(DateTime.UtcNow);
        AtomicFile.WriteIfChanged(Path.Combine(output, "build-evidence.json"), JsonSerializer.SerializeToUtf8Bytes(new
        {
            schema = 2,
            preset,
            status = "RUNNING",
            testsStatus = "NOT RUN",
            startedUnixNs = started
        }, Json));
        SourceSnapshot source = SourceSnapshot.Capture(root, name => phases?.Mark("prepare.source-snapshot." + name));
        AtomicFile.WriteIfChanged(Path.Combine(output, "build-evidence.json"), JsonSerializer.SerializeToUtf8Bytes(new
        {
            schema = 2,
            preset,
            status = "RUNNING",
            testsStatus = "NOT RUN",
            sourceBefore = source,
            startedUnixNs = started
        }, Json));
        (GitSnapshot git, string? gitStatus, bool gitReused) = await CaptureGitAsync(root, environment, cancellationToken,
            previous?.Source == source ? previous : null);
        phases?.Mark("prepare.source-snapshot.git");
        return new(root, preset, environment, new(root, source, git, gitStatus), gitReused, chain);
    }

    public void SetConfiguration(string configuration, string target, string? sanitizer,
        string compiler, string? compilerVersion = null, string? architecture = null, ulong seed = 7351)
    {
        EnsureOpen();
        document.Configuration = configuration;
        document.Target = target;
        document.Sanitizer = sanitizer;
        document.Compiler = compiler;
        document.CompilerVersion = compilerVersion;
        document.Seed = seed;
        if (architecture is not null)
        {
            document.Architecture = architecture;
        }
    }

    /// <summary>컴파일러가 검증한 도구 모음인지(toolchainVerified)와 STL 최소 Clang 확인 결과(stlClangCheck — Windows 밖은 null)를 남긴다.</summary>
    public void SetToolchainVerified(bool verified, string? stlClangCheck)
    {
        EnsureOpen();
        document.ToolchainVerified = verified;
        document.StlClangCheck = stlClangCheck;
    }

    /// <summary>직전 실행 report를 제거한다. 이 evidence의 out/preset 내부 파일만 지정할 수 있다.</summary>
    public void BeginTests(string? reportPath = null)
    {
        EnsureOpen();
        if (testsStartedUnixNs != 0)
        {
            throw new InvalidOperationException("Tests already started for this evidence");
        }

        string output = Path.GetFullPath(OutputDirectory);
        runnerReport = Path.GetFullPath(reportPath ?? Path.Combine(output, "foundation-report.json"));
        if (!DirectoryPath.IsStrictlyUnder(runnerReport, output))
        {
            throw new ArgumentException("Runner report must remain inside this evidence output directory", nameof(reportPath));
        }

        if (Directory.Exists(runnerReport))
        {
            throw new IOException("Runner report path is a directory");
        }

        if (File.Exists(runnerReport))
        {
            if ((File.GetAttributes(runnerReport) & FileAttributes.ReparsePoint) != 0)
            {
                throw new IOException("Runner report must not be a symbolic link");
            }

            File.Delete(runnerReport);
        }

        testsStartedUnixNs = UnixNanoseconds(DateTime.UtcNow);
    }

    public async Task<ProcessResult> RunAsync(ProcessSpec spec, bool tests = false,
        CancellationToken cancellationToken = default)
    {
        EnsureOpen();
        if (tests && testsStartedUnixNs == 0)
        {
            BeginTests();
        }

        long started = Stopwatch.GetTimestamp();
        try
        {
            ProcessResult result = await ProcessRunner.RunAsync(spec, cancellationToken);
            RecordStep(Path.GetFileName(spec.FileName), [spec.FileName, .. spec.Arguments], result.ExitCode,
                Stopwatch.GetElapsedTime(started), tests);
            return result;
        }
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            RecordStep(Path.GetFileName(spec.FileName), [spec.FileName, .. spec.Arguments], -1,
                Stopwatch.GetElapsedTime(started), tests, error.Message);
            throw;
        }
    }

    public void RecordStep(string name, IReadOnlyList<string> command, int exitCode, TimeSpan duration,
        bool tests = false, string? error = null)
    {
        EnsureOpen();
        if (duration < TimeSpan.Zero)
        {
            throw new ArgumentOutOfRangeException(nameof(duration));
        }

        document.Steps.Add(new(name, command.ToArray(), exitCode, checked(duration.Ticks * 100),
            exitCode == 0 && error is null ? "PASS" : "FAIL", tests, error));
    }

    /// <summary>항상 실제 실패 상태를 저장한다. 반환 Status를 확인하고 CLI 종료 코드를 정한다.</summary>
    public async Task<BuildEvidenceDocument> FinishAsync(string? error = null,
        CancellationToken cancellationToken = default)
    {
        EnsureOpen();
        finished = true;
        string? snapshotError = null;
        Phases?.Skip();
        try
        {
            document.SourceAfter = SourceSnapshot.Capture(root, name => Phases?.Mark("finish.source-snapshot." + name));
            document.SourceStableDuringRun = document.SourceBefore == document.SourceAfter;
        }
        catch (Exception captureError) when (captureError is IOException or UnauthorizedAccessException)
        {
            document.SourceStableDuringRun = false;
            snapshotError = "Cannot capture final source inputs: " + captureError.Message;
        }

        // 바깥 빌드가 끝에 다시 묻으므로, 이어 도는 빌드는 소스와 HEAD가 그대로면 시작의 상태를 쓴다.
        (GitSnapshot gitAfter, string? gitStatusAfter, bool gitReused) = await CaptureGitAsync(root, environment, cancellationToken,
            chain is not null && document.SourceStableDuringRun ? AtStart : null);
        document.GitAfter = gitAfter;
        document.GitAfterFromStart = gitReused;
        // 소스를 끝까지 읽지 못했으면 남기지 않는다. 다음 빌드가 직접 찍는다.
        if (chain is not null && document.SourceAfter is not null)
        {
            chain.Latest = new(root, document.SourceAfter, gitAfter, gitStatusAfter);
        }

        document.FinishedUnixNs = UnixNanoseconds(DateTime.UtcNow);
        if (Phases is not null)
        {
            Phases.Mark("finish.source-snapshot.git");
            document.Steps.AddRange(Phases.Take());
            Console.WriteLine(BuildPhases.Summary(Phases.Elapsed, document.Steps));
        }

        List<EvidenceStep> testSteps = document.Steps.Where(step => step.Tests).ToList();
        document.TestsStatus = testSteps.Count == 0 ? "NOT RUN" : testSteps.All(step => step.Status == "PASS") ? "PASS" : "FAIL";
        document.Error = snapshotError ?? (!document.SourceStableDuringRun ? "Source inputs changed during the build/test interval" : error);
        if (document.Error is null && document.Steps.Any(step => step.Status == "FAIL"))
        {
            document.Error = "One or more executed steps failed";
        }

        InspectRunner(testSteps.Count != 0);
        if (testSteps.Count != 0 && !document.RunnerReportCurrent)
        {
            document.Error ??= "No current valid runner report for this test execution";
        }

        document.Status = document.Error is null ? "PASS" : "FAIL";
        Directory.CreateDirectory(OutputDirectory);
        AtomicFile.WriteIfChanged(EvidencePath, JsonSerializer.SerializeToUtf8Bytes(document, Json));
        return document;
    }

    private void InspectRunner(bool testsRan)
    {
        document.RunnerReport = Path.GetRelativePath(root, runnerReport ?? Path.Combine(OutputDirectory, "foundation-report.json")).Replace('\\', '/');
        if (!testsRan || testsStartedUnixNs == 0 || runnerReport is null || !File.Exists(runnerReport))
        {
            return;
        }

        if (UnixNanoseconds(File.GetLastWriteTimeUtc(runnerReport)) + 2000000000L < testsStartedUnixNs)
        {
            document.RunnerReportError = "Runner report predates this test execution";
            return;
        }

        try
        {
            byte[] bytes = File.ReadAllBytes(runnerReport);
            using JsonDocument report = JsonDocument.Parse(bytes);
            if (!report.RootElement.TryGetProperty("failures", out JsonElement failures) || !failures.TryGetInt32(out int count) || count < 0 ||
                !report.RootElement.TryGetProperty("tests", out JsonElement tests) || tests.ValueKind != JsonValueKind.Array || tests.GetArrayLength() == 0)
            {
                throw new InvalidDataException("Runner report lacks failures/tests contract");
            }

            document.RunnerReportCurrent = true;
            document.RunnerReportSha256 = Convert.ToHexStringLower(SHA256.HashData(bytes));
            bool nonPassing = tests.EnumerateArray().Any(test => test.ValueKind != JsonValueKind.Object ||
                !test.TryGetProperty("status", out JsonElement status) || status.ValueKind != JsonValueKind.String || status.GetString() != "PASS");
            if (count != 0 || nonPassing)
            {
                document.TestsStatus = "FAIL";
                document.Error ??= "Runner report contains test failures";
            }
        }
        catch (Exception error) when (error is IOException or JsonException or InvalidDataException)
        {
            document.RunnerReportError = error.Message;
        }
    }

    private void EnsureOpen()
    {
        if (finished)
        {
            throw new InvalidOperationException("Evidence already finished");
        }
    }

    private static long UnixNanoseconds(DateTime value) => checked((value.ToUniversalTime().Ticks - DateTime.UnixEpoch.Ticks) * 100);

    // git 상태와, status를 받았으면 그 출력(-z)이다. 항목은 git이 -z 없이 내는 것과 같은 모양이되 경로를 따옴표로 감싸지 않는다(한글 경로를 읽을 수 있다).
    // sameSource는 소스가 지금과 같은 앞 빌드의 snapshot이다. HEAD도 같으면 그 상태를 그대로 쓴다. 내용을 바꾸지 않고 커밋한 파일도 상태가 달라지므로 HEAD를 본다.
    private static async Task<(GitSnapshot Snapshot, string? Status, bool Reused)> CaptureGitAsync(string root,
        IReadOnlyDictionary<string, string?>? environment, CancellationToken cancellationToken, EvidenceSnapshot? sameSource)
    {
        (string? head, string? headError) = await RunGitAsync(["rev-parse", "HEAD"]);
        if (sameSource?.GitStatus is not null && head is not null && head.Trim() == sameSource.Git.Head)
        {
            return (sameSource.Git, sameSource.GitStatus, true);
        }

        (string? status, string? statusError) = await RunGitAsync(["status", "--porcelain=v1", "-z", "--untracked-files=all"]);
        string[] entries = [];
        if (status is not null)
        {
            try
            {
                entries = [.. GitStatus.Parse(status).Select(entry => $"{entry.Staged}{entry.Unstaged} " +
                    (entry.OriginalPath is null ? entry.Path : $"{entry.OriginalPath} -> {entry.Path}"))];
            }
            catch (InvalidDataException error)
            {
                (status, statusError) = (null, error.Message);
            }
        }

        return (new(head?.Trim(), status is null ? null : entries.Length != 0, entries, headError, statusError), status, false);

        async Task<(string? Output, string? Error)> RunGitAsync(string[] arguments)
        {
            try
            {
                ProcessResult result = await ProcessRunner.RunAsync(new("git", ["-C", root, .. arguments], root, environment, Timeout: GitTimeout),
                    cancellationToken);
                return result.ExitCode == 0 ? (result.StdOut, null) : (null, result.StdErr.Trim());
            }
            catch (Exception error) when (error is IOException or System.ComponentModel.Win32Exception or TimeoutException)
            {
                return (null, error.Message);
            }
        }
    }
}
