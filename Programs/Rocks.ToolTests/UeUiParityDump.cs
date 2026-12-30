using System.Globalization;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>
/// 설치한 UE 5.8로 UI 기준값을 받는다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.4절). 덤프 프로젝트를 작업 폴더에 복사해
/// 빌드·실행하고, 결과에 판·해시 머리를 붙여 <c>Extras/UeUiParityDump/Baselines</c>에 쓴 뒤 시험 헤더를 다시 만든다.
/// </summary>
internal static class UeUiParityDump
{
    private const string DefaultEngine = @"C:\Program Files\Epic Games\UE_5.8";
    private const string EngineVariable = "ROCKS_UE_ROOT";
    private const string ProjectFile = "UeUiParityDump.uproject";
    private const string ScenesFile = "Scenes.json";

    // UE 빌드·실행 상한이다. 첫 빌드는 엔진 모듈 적재까지 몇 분 걸린다.
    private static readonly TimeSpan BuildTimeout = TimeSpan.FromMinutes(30);
    private static readonly TimeSpan RunTimeout = TimeSpan.FromMinutes(15);

    public static async Task<int> RunAsync(string root, string? engineOption, string? workOption)
    {
        string engine = Path.GetFullPath(engineOption ?? Environment.GetEnvironmentVariable(EngineVariable) ?? DefaultEngine);
        string? versionProblem = CheckEngineVersion(engine);
        if (versionProblem is not null)
        {
            Console.Error.WriteLine(versionProblem);
            return 1;
        }

        string work = Path.GetFullPath(workOption ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Rocks", "out", "UeUiParityDump"));
        PrepareWork(root, work);
        string project = Path.Combine(work, ProjectFile);

        string buildLog = Path.Combine(work, "build.log");
        ProcessResult build = await ProcessRunner.RunAsync(new ProcessSpec(
            "cmd.exe",
            [
                "/c", Path.Combine(engine, @"Engine\Build\BatchFiles\Build.bat"), UeUiParityTables.TargetName, "-Project=" + project,
                .. UeUiParityTables.BuildArguments,
            ],
            work,
            Timeout: BuildTimeout));
        await File.WriteAllTextAsync(buildLog, build.StdOut + build.StdErr);
        if (build.ExitCode != 0)
        {
            Console.Error.WriteLine($"Unreal build failed with exit code {build.ExitCode}; see {buildLog}");
            return 1;
        }

        string runLog = Path.Combine(work, "run.log");
        ProcessResult run = await ProcessRunner.RunAsync(new ProcessSpec(
            Path.Combine(engine, @"Engine\Binaries\Win64\UnrealEditor-Cmd.exe"),
            [project, .. UeUiParityTables.RunArguments],
            work,
            Timeout: RunTimeout));
        await File.WriteAllTextAsync(runLog, run.StdOut + run.StdErr);
        string output = run.StdOut + run.StdErr;
        var date = DateOnly.FromDateTime(DateTime.Now);
        // 해시는 UE가 실제로 빌드·읽은 작업 폴더 사본에서 잰다. 덤프 중 저장소 원본이 바뀌면 기준값이 낡은 것으로 잡힌다(47.4절).
        string sceneHash = UeUiParityTables.SceneHash(await File.ReadAllBytesAsync(Path.Combine(work, ScenesFile)));
        string dumpHash = UeUiParityTables.DumpCodeHash(work);
        var baselines = new List<(string Path, string Text)>();
        foreach (string suite in UeUiParityTables.Suites)
        {
            string test = $"{UeUiParityTables.TestPrefix}.{suite}";
            string success = $"Result={{Success}} Name={{{suite}}} Path={{{test}}}";
            string dump = Path.Combine(work, "Dump", suite + ".json");
            if (!output.Contains(success, StringComparison.Ordinal) || !File.Exists(dump))
            {
                Console.Error.WriteLine($"Unreal test {test} did not succeed (exit code {run.ExitCode}); see {runLog}");
                return 1;
            }

            string text = UeUiParityTables.BaselineFile(suite, await File.ReadAllTextAsync(dump), sceneHash, dumpHash, date);
            baselines.Add((Path.Combine(root, UeUiParityTables.BaselinesDirectory, suite + ".json"), text));
        }

        foreach ((string path, string text) in baselines)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            await File.WriteAllTextAsync(path, text, new UTF8Encoding(false));
            Console.WriteLine("updated " + Path.GetRelativePath(root, path).Replace('\\', '/'));
        }

        if (UeUiParityTables.Run(root, write: true))
        {
            Console.WriteLine("updated " + UeUiParityTables.OutputPath);
        }

        return 0;
    }

    // Engine/Build/Build.version가 기준 판인지 본다. 아니면 이유를 돌려준다.
    private static string? CheckEngineVersion(string engine)
    {
        string path = Path.Combine(engine, "Engine", "Build", "Build.version");
        if (!File.Exists(path))
        {
            return $"Unreal Engine not found: {path} does not exist (pass --engine or set {EngineVariable})";
        }

        using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(path));
        JsonElement top = document.RootElement;
        string version = string.Join('.', new[] { "MajorVersion", "MinorVersion", "PatchVersion" }
            .Select(name => top.GetProperty(name).GetInt32().ToString(CultureInfo.InvariantCulture)));
        int changelist = top.GetProperty("Changelist").GetInt32();
        if (version != UeUiParityTables.EngineVersion || changelist != UeUiParityTables.EngineChangelist)
        {
            return $"Unreal Engine at {engine} is {version} changelist {changelist}; baselines need {UeUiParityTables.EngineVersion} " +
                   $"changelist {UeUiParityTables.EngineChangelist}";
        }

        return null;
    }

    // 작업 폴더에 프로젝트·소스·정규화한 장면을 둔다. 이전 소스와 덤프 결과는 지운다(작업 폴더는 이 명령만 쓴다).
    private static void PrepareWork(string root, string work)
    {
        string tool = Path.Combine(root, UeUiParityTables.ToolRoot);
        Directory.CreateDirectory(work);
        foreach (string stale in new[] { "Source", "Dump" }.Select(name => Path.Combine(work, name)).Where(Directory.Exists))
        {
            Directory.Delete(stale, recursive: true);
        }

        File.Copy(Path.Combine(tool, ProjectFile), Path.Combine(work, ProjectFile), overwrite: true);
        string source = Path.Combine(tool, "Source");
        foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            string target = Path.Combine(work, "Source", Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target, overwrite: true);
        }

        File.WriteAllBytes(Path.Combine(work, ScenesFile), UeUiParityTables.CanonicalScenes(root));
    }
}
