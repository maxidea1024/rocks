using System.Diagnostics;
using System.Reflection;
using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class Verify
{
    public static void That(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    public static void Equal<T>(T expected, T actual, string message)
    { That(EqualityComparer<T>.Default.Equals(expected, actual), $"{message}: expected={expected}; actual={actual}"); }

    public static void Contains(string expected, string actual, string message)
    { That(actual.Contains(expected, StringComparison.Ordinal), $"{message}: missing '{expected}' in:\n{actual}"); }

    public static void Throws<T>(Action action) where T : Exception
    {
        try
        {
            action();
        }
        catch (T)
        {
            return;
        }

        throw new InvalidOperationException("Expected " + typeof(T).Name);
    }

    public static async Task ThrowsAsync<T>(Func<Task> action) where T : Exception
    {
        try
        {
            await action();
        }
        catch (T)
        {
            return;
        }

        throw new InvalidOperationException("Expected " + typeof(T).Name);
    }
}

internal sealed class TemporaryDirectory : IDisposable
{
    private readonly string parent;

    public TemporaryDirectory()
    {
        Root = Directory.CreateTempSubdirectory("rocks-tools-").FullName;
        parent = Path.GetDirectoryName(Root)!;
    }

    public string Root { get; }

    public string FilePath(string relative) => Path.Combine(Root, relative);

    public void Write(string relative, string content)
    {
        string path = FilePath(relative);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, content, new UTF8Encoding(false, true));
    }

    public void Dispose()
    {
        string path = Path.GetFullPath(Root);
        if (Path.GetDirectoryName(path) != parent || !Path.GetFileName(path).StartsWith("rocks-tools-", StringComparison.Ordinal))
        {
            throw new InvalidOperationException("Refusing cleanup outside owned fixture");
        }

        if (Directory.Exists(path))
        {
            // git은 object 파일을 읽기 전용으로 만든다. Windows는 그런 파일을 지우지 못한다.
            foreach (FileInfo file in new DirectoryInfo(path).EnumerateFiles("*", new EnumerationOptions
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint
            }))
            {
                if (file.IsReadOnly)
                {
                    file.IsReadOnly = false;
                }
            }

            Directory.Delete(path, recursive: true);
        }
    }
}

internal sealed class TestSuite
{
    private readonly SortedDictionary<string, TestCase> tests = new(StringComparer.Ordinal);

    private readonly Lock outputLock = new();

    private readonly TextWriter output;

    private readonly TextWriter errorOutput;

    // output·errorOutput은 결과 줄과 실패 내용을 받을 곳이다(기본은 표준 출력·표준 오류). 러너 자체를 시험할
    // 때 안쪽 [FAIL] 줄이 바깥 로그에 섞이지 않게 바꾼다.
    public TestSuite(TextWriter? output = null, TextWriter? errorOutput = null)
    {
        this.output = output ?? Console.Out;
        this.errorOutput = errorOutput ?? Console.Error;
    }

    public void Add(string name, Action action, bool exclusive = false) => Add(name, () =>
    {
        action();
        return Task.CompletedTask;
    }, exclusive);

    // exclusive는 프로세스 전역 상태(환경 변수·현재 디렉터리 등)를 바꾸는 시험이다. 병렬 실행에서도
    // 다른 시험과 겹치지 않게 병렬 묶음이 끝난 뒤 하나씩 돈다.
    public void Add(string name, Func<Task> action, bool exclusive = false) => tests.Add(name, new TestCase(action, exclusive));

    // 등록한 시험 이름이다(이름 순서).
    public IReadOnlyCollection<string> Names => tests.Keys;

    // 이름이 조건에 맞는 시험만 남긴다(--filter). 남은 시험이 없으면 RunAsync가 실패한다.
    public void Retain(Func<string, bool> keep)
    {
        foreach (string name in tests.Keys.Where(name => !keep(name)).ToList())
        {
            tests.Remove(name);
        }
    }

    // parallelism은 동시에 실행할 시험 수다(1이면 이름 순서대로 하나씩). 병렬이면 [PASS]/[FAIL] 줄은 끝난
    // 순서로 찍히지만 JSON 보고서는 언제나 이름 순서다. 시험마다 자기 임시 디렉터리만 써야 한다.
    // only를 주면 그 이름의 시험만 돌린다(--only — 고친 시험만 다시 돌릴 때 쓴다). 등록되지 않은 이름은 오류다(오타로 0건이 통과로
    // 보이지 않게). 전체 보고가 아니므로 검증 체인은 쓰지 않는다.
    public async Task<int> RunAsync(string? jsonPath, ulong seed, int parallelism = 1, IReadOnlyCollection<string>? only = null)
    {
        ArgumentOutOfRangeException.ThrowIfLessThan(parallelism, 1);
        if (tests.Count == 0)
        {
            throw new InvalidOperationException("No test cases registered");
        }

        if (only is not null)
        {
            string[] unknown = only.Where(name => !tests.ContainsKey(name)).Order(StringComparer.Ordinal).ToArray();
            if (only.Count == 0 || unknown.Length != 0)
            {
                throw new ArgumentException("--only names no registered test case: " + string.Join(", ", unknown));
            }

            foreach (string name in tests.Keys.Where(name => !only.Contains(name)).ToArray())
            {
                tests.Remove(name);
            }
        }

        if (jsonPath is not null)
        {
            jsonPath = Path.GetFullPath(jsonPath);
            if (Directory.Exists(jsonPath))
            {
                throw new IOException("JSON report path is a directory");
            }

            Directory.CreateDirectory(Path.GetDirectoryName(jsonPath)!);
            // 실행 전 출력 경로의 접근 가능성을 확인한다. 최종 파일은 AtomicFile로 게시한다.
            string probe = jsonPath + ".probe-" + Guid.NewGuid().ToString("N");
            using (new FileStream(probe, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            { }

            File.Delete(probe);
        }

        string[] names = [.. tests.Keys];
        TestResult[] results = new TestResult[names.Length];
        if (parallelism == 1)
        {
            for (int index = 0; index < names.Length; ++index)
            {
                results[index] = await RunOneAsync(names[index]);
            }
        }
        else
        {
            using SemaphoreSlim gate = new(parallelism, parallelism);
            List<Task> running = [];
            for (int index = 0; index < names.Length; ++index)
            {
                if (tests[names[index]].Exclusive)
                {
                    continue;
                }

                int slot = index;
                await gate.WaitAsync();
                running.Add(Task.Run(async () =>
                {
                    try
                    {
                        results[slot] = await RunOneAsync(names[slot]);
                    }
                    finally
                    {
                        gate.Release();
                    }
                }));
            }

            await Task.WhenAll(running);
            for (int index = 0; index < names.Length; ++index)
            {
                if (tests[names[index]].Exclusive)
                {
                    results[index] = await RunOneAsync(names[index]);
                }
            }
        }

        int failures = results.Count(result => result.Error is not null);
        if (jsonPath is not null)
        {
            var entries = results.Select(result => new
            {
                name = result.Name,
                status = result.Error is null ? "PASS" : "FAIL",
                failures = result.Error is null ? 0 : 1,
                duration_ns = result.DurationNs,
                error = result.Error,
            }).ToList();
            AtomicFile.WriteIfChanged(jsonPath, JsonSerializer.SerializeToUtf8Bytes(
                new { schema = 1, seed, repeat = 1, failures, tests = entries }, new JsonSerializerOptions { WriteIndented = true }));
        }

        // 프로그램이 없어 확인하지 못한 시험은 까닭이 모두 같다. 시험마다 되풀이하지 않고 한 번만 알린다. 통과는 아니므로 실패로 센다.
        var missing = results.Where(result => result.Missing is not null).GroupBy(result => result.Missing!.Message, StringComparer.Ordinal).ToList();
        foreach (var group in missing)
        {
            errorOutput.WriteLine($"{group.Count()} test cases are not verified: {group.Key}");
        }

        string reasons = string.Concat(missing.Select(group => $" ({group.Count()} because {group.First().Missing!.Tool} was not found)"));
        output.WriteLine($"{tests.Count} test cases, {failures} failures{reasons}");
        return failures == 0 ? 0 : 1;
    }

    private async Task<TestResult> RunOneAsync(string name)
    {
        long started = Stopwatch.GetTimestamp();
        string? error = null;
        MissingToolException? missing = null;
        try
        {
            await tests[name].Action();
        }
        catch (MissingToolException failure)
        {
            missing = failure;
            error = failure.Message;
        }
        catch (Exception failure) when (failure is not OutOfMemoryException)
        {
            error = failure.ToString();
        }

        long duration = checked(Stopwatch.GetElapsedTime(started).Ticks * 100);
        lock (outputLock)
        {
            output.WriteLine($"[{(error is null ? "PASS" : "FAIL")}] {name}{(missing is null ? "" : $" (needs {missing.Tool})")}");
            if (error is not null && missing is null)
            {
                errorOutput.WriteLine(error);
            }
        }

        return new TestResult(name, duration, error, missing);
    }

    private sealed record TestCase(Func<Task> Action, bool Exclusive);

    private sealed record TestResult(string Name, long DurationNs, string? Error, MissingToolException? Missing);
}

internal sealed class Options
{
    private readonly Dictionary<string, string> values = new(StringComparer.Ordinal);

    public List<string> ClangArguments { get; } = [];

    // --program <이름>=<경로>(여러 번): native 하니스가 쓸 다른 실행 파일이다(Modular 시험 동반 타깃 — Docs/Design/BuildTargets 3.8절
    // BS8d6). 없는 이름은 시험 실행 파일 옆에서 찾는다(--target-programs가 있으면 그 타깃이 만들지 않는 프로그램이다).
    public Dictionary<string, string> Programs { get; } = new(StringComparer.Ordinal);

    // --target-programs: --program 목록이 시험 타깃이 만드는 실행 파일 전부다(test 명령이 준다 — BuildTargets 3.8절 BS8d7). 목록에 없는
    // 프로그램의 시험은 등록하지 않는다. 목록에 있는데 파일이 없으면 시험이 실패한다. 손으로 돌릴 때는 주지 않는다.
    public bool TargetPrograms { get; private set; }

    // --host-module <경로>: Modular 시험 실행 파일의 호스트 공유 라이브러리다(크래시 probe 함수가 그 안에 있다 — BS8d6). 없으면 Monolithic이다.
    public string? HostModule => Optional("host-module");

    // native 하니스가 Modular 실행 파일을 보는가다(호스트 공유 라이브러리를 받았다).
    public bool Modular => HostModule is not null;

    public bool Asan { get; private set; }

    // third-party·표 생성·format 명령: 대상을 실제로 고친다(없으면 차이만 보고).
    public bool Write { get; private set; }

    public string Root => Path.GetFullPath(Required("root"));

    public string? Json => Optional("json");

    public ulong Seed => values.TryGetValue("seed", out string? value) ? ulong.Parse(value, System.Globalization.CultureInfo.InvariantCulture) : 7351;

    // --jobs: 병렬로 돌릴 시험 수(지원하는 명령만 쓴다). 없으면 기본값을 돌려준다.
    public int Jobs(int fallback)
    {
        if (!values.TryGetValue("jobs", out string? value))
        {
            return fallback;
        }

        if (!int.TryParse(value, System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out int jobs) || jobs < 1)
        {
            throw new ArgumentException("--jobs must be a positive integer");
        }

        return jobs;
    }

    // --only <이름>[,<이름>…]: 그 시험만 돌린다(TestSuite.RunAsync). 없으면 null(전부)이다.
    public IReadOnlyCollection<string>? Only => values.TryGetValue("only", out string? value)
        ? value.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToHashSet(StringComparer.Ordinal)
        : null;

    public string Required(string key) => values.TryGetValue(key, out string? value) && value.Length != 0 ? value :
        throw new ArgumentException("Missing --" + key);

    public string? Optional(string key) => values.GetValueOrDefault(key);

    public static Options Parse(string[] arguments)
    {
        Options result = new();
        HashSet<string> allowed = new(StringComparer.Ordinal) { "root", "json", "seed", "native-executable",
            "compiler", "metacompiler", "meta-frontend", "formatter", "dotnet", "compile-commands", "jobs", "filter", "only", "output", "host-module", "engine", "work", "rules" };
        for (int index = 0; index < arguments.Length; ++index)
        {
            string argument = arguments[index];
            if (argument == "--asan")
            {
                if (result.Asan)
                {
                    throw new ArgumentException("Duplicate --asan");
                }

                result.Asan = true;
                continue;
            }

            if (argument == "--target-programs")
            {
                if (result.TargetPrograms)
                {
                    throw new ArgumentException("Duplicate --target-programs");
                }

                result.TargetPrograms = true;
                continue;
            }

            if (argument == "--write")
            {
                if (result.Write)
                {
                    throw new ArgumentException("Duplicate --write");
                }

                result.Write = true;
                continue;
            }

            if (!argument.StartsWith("--", StringComparison.Ordinal))
            {
                throw new ArgumentException("Unknown argument: " + argument);
            }

            int equals = argument.IndexOf('=');
            string key = equals < 0 ? argument[2..] : argument[2..equals];
            string value = equals >= 0 ? argument[(equals + 1)..] : ++index < arguments.Length ? arguments[index] :
                throw new ArgumentException("Missing value: " + argument);
            if (key == "clang-arg")
            {
                result.ClangArguments.Add(value);
            }
            else if (key == "program")
            {
                int split = value.IndexOf('=');
                if (split <= 0 || split == value.Length - 1 || !result.Programs.TryAdd(value[..split], Path.GetFullPath(value[(split + 1)..])))
                {
                    throw new ArgumentException("--program expects a unique <name>=<path>: " + value);
                }
            }
            else if (!allowed.Contains(key) || !result.values.TryAdd(key, value))
            {
                throw new ArgumentException("Unknown or duplicate option: " + key);
            }
        }

        return result;
    }
}

internal static class SelfProcess
{
    public static ProcessSpec Command(IReadOnlyList<string> arguments, string workingDirectory,
        TimeSpan? timeout = null, string? input = null)
    {
        string executable = Environment.ProcessPath ?? throw new InvalidOperationException("Cannot locate current process");
        List<string> actual = [];
        if (Path.GetFileNameWithoutExtension(executable).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
        {
            actual.Add(Assembly.GetExecutingAssembly().Location);
        }

        actual.AddRange(arguments);
        return new(executable, actual, workingDirectory, StandardInput: input, Timeout: timeout ?? TimeSpan.FromSeconds(60));
    }

    // 자식이 ReportReady를 부른 뒤부터 deadline을 재며 실행한다. 제한이 지난 뒤의 동작을 보는 시험이 쓴다: 바쁜 컴퓨터에서는 자식이 켜지는 데만 제한을
    // 넘길 수 있다. 준비를 알리지 않는 자식은 ReadyLimit 뒤부터 잰다. onReady는 준비를 알린 때 부른다.
    public static Task<ProcessResult> RunWithDeadlineAfterReadyAsync(IReadOnlyList<string> arguments, string workingDirectory,
        TimeSpan deadline, string? input = null, Action? onReady = null)
    {
        TaskCompletionSource ready = new(TaskCreationOptions.RunContinuationsAsynchronously);
        ProcessSpec command = Command(arguments, workingDirectory, deadline, input) with
        {
            OnErrorLine = line =>
            {
                if (line == ReadyLine)
                {
                    onReady?.Invoke();
                    ready.TrySetResult();
                }
            }
        };
        return ProcessRunner.RunAsync(command, ready.Task.WaitAsync(ReadyLimit), CancellationToken.None);
    }

    // 시험의 자식이 준비를 마쳤다고 알린다(RunWithDeadlineAfterReadyAsync).
    public static void ReportReady() => Console.Error.Write(ReadyLine + "\n");

    private const string ReadyLine = "ready";
    private static readonly TimeSpan ReadyLimit = TimeSpan.FromSeconds(60);
}
