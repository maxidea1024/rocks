using Rocks.Build;

/// <summary>
/// 액션을 도는 순서의 검사다(Docs/Design/BuildTargets 3.5절 BS1d).
/// <list type="bullet">
/// <item>자리(<see cref="ActionSlots"/>): 먼저 기다린 순서로 주고, 미룬 액션은 다른 액션이 기다리지 않을 때만 받는다. 취소된 액션은 자리를 쓰지 않는다.</item>
/// <item>빌드: 공개 헤더 검사는 실행 파일을 링크한 뒤에 돈다. 실행 중 적재 모듈이 있어 실행 파일이 계획의 끝에 있어도 같다.</item>
/// </list>
/// </summary>
internal static class ActionOrderTests
{
    internal static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        await CheckSlotsAsync();
        await CheckExpectedAsync();
        pass("action order: deferred actions get a slot only when nothing else waits, and cancelled waiters take none");
        await CheckBuildAsync(request, root);
        pass("action order: public header checks run after the executable is linked");
    }

    private static async Task CheckSlotsAsync()
    {
        var slots = new ActionSlots(1);
        await slots.AcquireAsync(deferred: true, expected: false, CancellationToken.None);
        using var cancellation = new CancellationTokenSource();
        Task check = slots.AcquireAsync(deferred: true, expected: false, CancellationToken.None);
        Task cancelled = slots.AcquireAsync(deferred: false, expected: false, cancellation.Token);
        Task first = slots.AcquireAsync(deferred: false, expected: false, CancellationToken.None);
        Task second = slots.AcquireAsync(deferred: false, expected: false, CancellationToken.None);
        Check(!check.IsCompleted && !cancelled.IsCompleted && !first.IsCompleted && !second.IsCompleted, "one slot is held by one action");

        cancellation.Cancel();
        try
        {
            await cancelled;
            throw new InvalidOperationException("A cancelled wait returned a slot.");
        }
        catch (OperationCanceledException)
        {
        }

        slots.Release();
        await first;
        Check(!second.IsCompleted && !check.IsCompleted, "the released slot goes to the first live waiter, not to the cancelled one");
        slots.Release();
        await second;
        Check(!check.IsCompleted, "a deferred action waits while another action waits, even if it came first");
        slots.Release();
        await check;
        slots.Release();
        Check(slots.AcquireAsync(deferred: false, expected: false, CancellationToken.None).IsCompletedSuccessfully &&
            !slots.AcquireAsync(deferred: false, expected: false, CancellationToken.None).IsCompleted, "every slot comes back exactly once");
    }

    // 곧 자리를 기다릴 액션을 알려 두면 그 수만큼의 빈 자리는 미룬 액션에 가지 않는다.
    private static async Task CheckExpectedAsync()
    {
        var slots = new ActionSlots(1);
        await slots.AcquireAsync(deferred: false, expected: false, CancellationToken.None);
        Task check = slots.AcquireAsync(deferred: true, expected: false, CancellationToken.None);
        slots.Expect();
        slots.Release();
        Check(!check.IsCompleted, "a deferred action does not take the slot of an action that is about to wait");
        Check(slots.AcquireAsync(deferred: false, expected: true, CancellationToken.None).IsCompletedSuccessfully, "the expected action gets the slot at once");
        slots.Release();
        await check;

        // 알린 액션이 기다리지 않고 끝나거나(선행 실패) 취소되면 자리는 미룬 액션에 돌아간다.
        slots.Expect();
        slots.Expect();
        slots.Release();
        Task last = slots.AcquireAsync(deferred: true, expected: false, CancellationToken.None);
        slots.Withdraw();
        Check(!last.IsCompleted, "one expected action is left");
        Check(slots.AcquireAsync(deferred: false, expected: true, new CancellationToken(true)).IsCanceled, "a cancelled action takes no slot");
        await last;

        // 자리가 남으면 미룬 액션도 돈다.
        var wide = new ActionSlots(2);
        wide.Expect();
        Check(wide.AcquireAsync(deferred: true, expected: false, CancellationToken.None).IsCompletedSuccessfully &&
            !wide.AcquireAsync(deferred: true, expected: false, CancellationToken.None).IsCompleted, "only the expected number of slots is kept free");
    }

    private static async Task CheckBuildAsync(NativeBuildRequest request, string root)
    {
        string fixture = Directory.CreateDirectory(Path.Combine(root, "action-order")).FullName;
        string Write(string relative, string content)
        {
            string path = Path.Combine(fixture, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
            return path;
        }

        Write("Library/Public/Library.h", "#pragma once\nint LibraryValue() noexcept;\n");
        string library = Write("Library/Library.cpp", "#include <Library.h>\nint LibraryValue() noexcept { return 3; }\n");
        string loaded = Write("Loaded/Loaded.cpp", "int LoadedValue() noexcept { return 4; }\n");
        string main = Write("App/Main.cpp", "#include <Library.h>\nint main() { return LibraryValue() == 3 ? 0 : 1; }\n");
        string[] checks = [.. Enumerable.Range(0, 3).Select(index =>
            Write($"Checks/Check{index}.cpp", $"#include <Library.h>\nint LibraryCheck{index}() noexcept {{ return 0; }}\n"))];
        NativeModuleInput[] modules =
        [
            new() { Name = "Library", Sources = [library], PublicIncludeDirectories = [Path.Combine(fixture, "Library", "Public")] },
            new() { Name = "Loaded", Sources = [loaded] },
            new() { Name = "App", Kind = NativeModuleKind.Executable, Sources = [main], PublicDependencies = ["Library"], DynamicModules = ["Loaded"] },
            new() { Name = "LibraryCheck", Sources = checks, PublicDependencies = ["Library"], PublicHeaderCheckOf = "Library", Unity = UnityMode.Off }
        ];
        // 하나씩 돌리므로 산출물의 쓰기 시각이 실행 순서다. 검사를 대상의 앞에 적어도 결과가 같아야 한다.
        NativeBuildResult built = await new NativeBuildEngine().BuildAsync(request with
        {
            RootDirectory = fixture,
            OutputDirectory = Path.Combine(fixture, "out"),
            Modules = modules,
            Targets = ["LibraryCheck", "App"],
            TargetName = null,
            MaxParallelism = 1
        });
        Check(built.Succeeded, "the build passes: " + built.Failure);
        NativeActionResult[] checkResults = [.. built.Actions.Where(action => action.Module == "LibraryCheck")];
        DateTime linked = File.GetLastWriteTimeUtc(built.ModuleOutputs["App"]);
        Check(checkResults.Count(action => action.Kind == "Compile" && action.Executed) == 3 &&
            checkResults.All(action => File.GetLastWriteTimeUtc(action.OutputPath) >= linked),
            "every header check runs after the link: " + string.Join(", ", checkResults.Select(action => action.Kind + " " + action.OutputPath)));
        Check(built.Actions.TakeLast(checkResults.Length).All(action => action.Module == "LibraryCheck"), "the report lists the header checks last");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
