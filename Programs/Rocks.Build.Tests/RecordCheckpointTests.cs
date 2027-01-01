using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 도는 중의 증분 기록 저장(<see cref="RecordCheckpoints"/>, Docs/Design/UnityBuildPch.ko.md 4.5절)의 검사다. 때와 액션을 시험이 붙잡아 두므로 시간에
/// 기대지 않는다.
/// <list type="bullet">
/// <item>확인: 시작하기 전에 끝난 액션만 남기고, 바뀐 입력·읽지 못한 입력·없어진 입력·취소를 구별하며, 도는 동안 기록을 막지 않는다.</item>
/// <item>늦은 확인: 우선순위를 낮추지 않고, 끝날 때까지 때마다 알린다.</item>
/// <item>강제 종료: 도는 중에 남긴 파일만으로 다음 빌드가 끝낸 컴파일을 다시 쓴다.</item>
/// <item>입력 변경: 확정한 기록은 남고 그 뒤의 기록만 버린다. 바뀌었다가 돌아온 입력도 빌드를 실패시킨다.</item>
/// </list>
/// </summary>
internal static class RecordCheckpointTests
{
    internal static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        string fixture = Directory.CreateDirectory(Path.Combine(root, "record-checkpoints")).FullName;
        await CheckTakesAsync(Directory.CreateDirectory(Path.Combine(fixture, "store")).FullName);
        pass("record checkpoints: only actions finished before a passed check are kept, and a running check blocks nothing");
        await CheckLateAsync(Directory.CreateDirectory(Path.Combine(fixture, "late")).FullName);
        pass("record checkpoints: a check keeps its priority, and one that does not finish is reported while it runs");
        await CheckKilledBuildAsync(request, Path.Combine(fixture, "killed"));
        pass("record checkpoints: a killed build keeps its finished compiles");
        await CheckChangedInputsAsync(request, Path.Combine(fixture, "changed"));
        pass("record checkpoints: a changed input drops only the unconfirmed records and stops the build even if it is changed back");
    }

    private static async Task CheckTakesAsync(string folder)
    {
        NativeAction Action(string id) => FixtureAction(folder, id);
        string[] Saved() => [.. new IncrementalStore(folder).Snapshot().Keys.Order(StringComparer.Ordinal)];

        var store = new IncrementalStore(folder);
        store.Publish(Action("first"), "key");
        bool unchanged = true;
        Exception? unreadable = null;
        Action during = () => store.Publish(Action("during"), "key");
        var notices = new List<string>();
        var checkpoints = new RecordCheckpoints(store, _ =>
        {
            during();
            return unreadable is null ? unchanged : throw unreadable;
        }, notices.Add);
        checkpoints.Take(CancellationToken.None);
        Check(Saved().SequenceEqual(["first"]) && checkpoints.IsConfirmed("first") && !checkpoints.IsConfirmed("during"),
            "an action that finishes during the check waits for the next one: " + string.Join(", ", Saved()));

        Check(notices is [string saved] && saved.StartsWith("Build records: saved 1 action record(s); the input check took ", StringComparison.Ordinal),
            "a passed check says what it saved: " + string.Join(" | ", notices));

        during = () => { };
        unreadable = new IOException("in use");
        checkpoints.Take(CancellationToken.None);
        Check(!checkpoints.InputsChanged && Saved().SequenceEqual(["first"]), "an unreadable input decides nothing");
        Check(notices.Count == 2 && notices[1].EndsWith("the next check tries again: in use", StringComparison.Ordinal), "an unreadable input is reported: " + notices[^1]);
        unreadable = null;
        checkpoints.Take(CancellationToken.None);
        Check(Saved().SequenceEqual(["during", "first"]), "the next check keeps it");
        checkpoints.Take(CancellationToken.None);
        Check(notices.Count == 4 && notices[3] == "Build records: no action finished since the previous check.", "a turn without new records is reported: " + notices[^1]);

        // 확정한 뒤 다시 돈 액션의 새 기록은 확정이 아니다.
        store.Publish(Action("first"), "other key");
        Check(!checkpoints.IsConfirmed("first") && checkpoints.IsConfirmed("during"), "a record written after the check is not confirmed");

        using (var cancellation = new CancellationTokenSource())
        {
            var cancelled = new RecordCheckpoints(store, stop =>
            {
                cancellation.Cancel();
                return true;
            });
            await cancelled.RunAsync(new CheckpointSchedule(_ => Task.CompletedTask), cancellation.Token);
            Check(!cancelled.InputsChanged && !cancelled.IsConfirmed("during"), "a cancelled check keeps nothing");
        }

        unchanged = false;
        checkpoints.Take(CancellationToken.None);
        Check(checkpoints.InputsChanged && Saved().SequenceEqual(["during", "first"]) && checkpoints.IsConfirmed("during") && !checkpoints.IsConfirmed("first"),
            "a changed input leaves the file and the confirmed records alone");
        var missing = new RecordCheckpoints(store, _ => throw new FileNotFoundException("gone"));
        await missing.RunAsync(new CheckpointSchedule(_ => Task.CompletedTask), CancellationToken.None);
        Check(missing.InputsChanged, "a missing input is a changed input, and the loop ends");

        // 확인이 붙잡혀 있어도 부른 쪽은 돌아오고 기록을 쓸 수 있다.
        using var entered = new ManualResetEventSlim();
        using var release = new ManualResetEventSlim();
        using var stop = new CancellationTokenSource();
        var slow = new RecordCheckpoints(store, _ =>
        {
            entered.Set();
            release.Wait();
            return true;
        });
        Task running = slow.RunAsync(new CheckpointSchedule(_ => Task.CompletedTask), stop.Token);
        entered.Wait();
        store.Publish(Action("beside"), "key");
        Check(!running.IsCompleted && store.Snapshot().ContainsKey("beside"), "records are written while a check runs");
        stop.Cancel();
        release.Set();
        await running;
    }

    // 확인 하나를 붙잡아 두고, 늦었다는 때도 시험이 직접 정한다.
    private static async Task CheckLateAsync(string folder)
    {
        var store = new IncrementalStore(folder);
        store.Publish(FixtureAction(folder, "first"), "key");
        using var release = new ManualResetEventSlim();
        using var late = new SemaphoreSlim(0);
        using var told = new SemaphoreSlim(0);
        using var taken = new SemaphoreSlim(0);
        using var stop = new CancellationTokenSource();
        ThreadPriority priority = default;
        var notices = new List<string>();
        var checkpoints = new RecordCheckpoints(store, _ =>
        {
            priority = Thread.CurrentThread.Priority;
            release.Wait();
            return true;
        }, notice =>
        {
            notices.Add(notice);
            told.Release();
        });
        int turns = 0;
        var lateWaits = new List<CancellationToken>();
        Task running = checkpoints.RunAsync(new CheckpointSchedule(token => turns++ == 0 ? Task.CompletedTask : Task.Delay(Timeout.Infinite, token),
            () => taken.Release(), token =>
            {
                lateWaits.Add(token);
                return late.WaitAsync(token);
            }), stop.Token);
        for (int count = 1; count <= 2; count++)
        {
            late.Release();
            await told.WaitAsync();
            Check(notices.Count == count && notices[^1].StartsWith("Build records: the input check has been running for ", StringComparison.Ordinal),
                "a check that does not finish is reported each time: " + string.Join(" | ", notices));
        }

        release.Set();
        await taken.WaitAsync();
        // 끝난 확인은 더 알리지 않는다: 알림 둘 뒤의 셋째 기다림이 취소됐고 새로 기다리지 않는다. 신호를 하나 더 주고 남은 수를 세면 안 된다.
        // SemaphoreSlim은 취소된 대기자를 나중에 빼므로 그 대기자가 신호를 가져갈 때가 있다.
        Check(notices.Count == 3 && notices[2].StartsWith("Build records: saved 1 action record(s)", StringComparison.Ordinal) && lateWaits.Count == 3 &&
            lateWaits[2].IsCancellationRequested,
            "a finished check is reported once and is no longer late: " + string.Join(" | ", notices));
        // 낮춘 스레드는 CPU가 꽉 찬 PC에서 컴파일러에 밀려 끝나지 않는다(2026-12-31, 25분 동안 CPU 2초).
        Check(priority == ThreadPriority.Normal, $"a check runs at normal priority: {priority}");
        stop.Cancel();
        await running;
    }

    private static NativeAction FixtureAction(string folder, string id)
    {
        string output = Path.Combine(folder, "a.obj");
        if (!File.Exists(output))
        {
            File.WriteAllText(output, "object");
        }

        return new(id, "Fixture", "Archive", "tool", [], [output], [], [], [], [], []);
    }

    // 도는 중에 남긴 파일을 떠 두고, 취소가 쓴 파일 대신 그것을 되돌려 강제로 꺼진 빌드를 흉내 낸다.
    private static async Task CheckKilledBuildAsync(NativeBuildRequest request, string folder)
    {
        var build = new HeldBuild(request, folder);
        using var cancellation = new CancellationTokenSource();
        Task<NativeBuildResult> running = build.StartAsync(cancellation.Token);
        await ReachAsync(build.MainHeld, running);
        await build.CheckpointAsync();
        string records = Path.Combine(build.Output, "native-cache.json");
        byte[] kept = File.ReadAllBytes(records);
        cancellation.Cancel();
        try
        {
            await running;
            throw new InvalidOperationException("The cancelled build returned a result.");
        }
        catch (OperationCanceledException)
        {
        }

        File.WriteAllBytes(records, kept);
        NativeBuildResult resumed = await build.RunAsync();
        Check(resumed.Succeeded && !Executed(resumed, "Library", "Compile") && Executed(resumed, "App", "Compile"),
            "the next build compiles only what the killed build did not finish: " + resumed.Failure);
    }

    private static async Task CheckChangedInputsAsync(NativeBuildRequest request, string folder)
    {
        var build = new HeldBuild(request, folder);
        Task<NativeBuildResult> running = build.StartAsync(CancellationToken.None);
        await ReachAsync(build.MainHeld, running);
        await build.CheckpointAsync();
        // 이미 끝난 Library의 소스를 고친다. 도는 액션이 자기 입력의 변경을 보면 그 액션이 바로 실패하므로, 그 액션의 입력이 아닌 것을 고쳐야
        // 도는 중의 확인만이 변경을 볼 수 있다. App 컴파일이 끝나 새 기록이 생긴 뒤에 확인한다.
        string original = File.ReadAllText(build.LibrarySource);
        File.WriteAllText(build.LibrarySource, original + "int Added() { return 1; }\n");
        build.ReleaseMain();
        await ReachAsync(build.ArchiveHeld, running);
        await build.CheckpointAsync();
        File.WriteAllText(build.LibrarySource, original);
        build.ReleaseArchive();
        NativeBuildResult failed = await running;
        Check(!failed.Succeeded && failed.Failure!.Contains("inputs changed during the build", StringComparison.Ordinal),
            "an input that changed and came back fails the build: " + failed.Failure);
        Check(Executed(failed, "Library", "Archive") && !Executed(failed, "App", "Link") && build.Processes == 3,
            "the running action finishes and no new action starts after the change is seen");

        NativeBuildResult repaired = await build.RunAsync();
        Check(repaired.Succeeded && !Executed(repaired, "Library", "Compile") && Executed(repaired, "App", "Compile") && Executed(repaired, "App", "Link"),
            "the confirmed compile is reused and the compile that finished after the change runs again: " + repaired.Failure);
    }

    // 붙잡은 자리에 이르기를 기다린다. 빌드가 먼저 끝나면 그 까닭으로 실패한다(끝없이 기다리지 않는다).
    private static async Task ReachAsync(Task held, Task<NativeBuildResult> running)
    {
        if (await Task.WhenAny(held, running) != held)
        {
            throw new InvalidOperationException("The build ended before the held action started: " + (await running).Failure);
        }
    }

    private static bool Executed(NativeBuildResult result, string module, string kind) =>
        result.Actions.Any(action => action.Module == module && action.Kind == kind && action.Executed);

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    // Library와 App을 하나씩 도는 작은 빌드다. App의 컴파일과 Library의 archive를 붙잡아 두고, 도는 중의 확인을 시험이 부를 때만 하게 한다.
    private sealed class HeldBuild
    {
        private readonly NativeBuildRequest request;

        private readonly TaskCompletionSource mainHeld = new(TaskCreationOptions.RunContinuationsAsynchronously);

        private readonly TaskCompletionSource mainReleased = new(TaskCreationOptions.RunContinuationsAsynchronously);

        private readonly TaskCompletionSource archiveHeld = new(TaskCreationOptions.RunContinuationsAsynchronously);

        private readonly TaskCompletionSource archiveReleased = new(TaskCreationOptions.RunContinuationsAsynchronously);

        // 확인을 하나 시작하게 하는 신호와, 그 확인이 끝난 알림이다.
        private readonly SemaphoreSlim start = new(0);

        private readonly SemaphoreSlim taken = new(0);

        // 지금까지 시작한 도구 프로세스 수다. 하나씩 도므로 순서가 정해져 있다: Library 컴파일, App 컴파일, Library archive, App 링크.
        private int processes;

        public HeldBuild(NativeBuildRequest request, string folder)
        {
            Directory.CreateDirectory(folder);
            LibrarySource = Path.Combine(folder, "Library.cpp");
            string main = Path.Combine(folder, "HeldMain.cpp");
            File.WriteAllText(LibrarySource, "int LibraryValue() noexcept { return 3; }\n");
            File.WriteAllText(main, "int LibraryValue() noexcept;\nint main() { return LibraryValue() == 3 ? 0 : 1; }\n");
            Output = Path.Combine(folder, "out");
            this.request = request with
            {
                RootDirectory = folder,
                OutputDirectory = Output,
                Modules =
                [
                    new() { Name = "Library", Sources = [LibrarySource] },
                    new() { Name = "App", Kind = NativeModuleKind.Executable, Sources = [main], PublicDependencies = ["Library"] }
                ],
                Targets = ["App"],
                TargetName = null,
                MaxParallelism = 1
            };
        }

        public string Output { get; }

        public string LibrarySource { get; }

        /// <summary>App의 컴파일이 시작하려는 때다(Library의 컴파일은 끝났다).</summary>
        public Task MainHeld => mainHeld.Task;

        /// <summary>Library의 archive가 도는 때다(App의 컴파일도 끝났고 링크만 남았다).</summary>
        public Task ArchiveHeld => archiveHeld.Task;

        /// <summary>지금까지 시작한 도구 프로세스 수다.</summary>
        public int Processes => Volatile.Read(ref processes);

        public void ReleaseMain() => mainReleased.SetResult();

        public void ReleaseArchive() => archiveReleased.SetResult();

        public Task<NativeBuildResult> RunAsync() => new NativeBuildEngine().BuildAsync(request);

        public Task<NativeBuildResult> StartAsync(CancellationToken cancellationToken) => new NativeBuildEngine().BuildAsync(request with
        {
            Checkpoints = new CheckpointSchedule(stop => start.WaitAsync(stop), () => taken.Release()),
            RunProcess = async (spec, stop) =>
            {
                switch (Interlocked.Increment(ref processes))
                {
                    case 2:
                        mainHeld.SetResult();
                        await mainReleased.Task.WaitAsync(stop);
                        break;
                    case 3:
                        archiveHeld.SetResult();
                        await archiveReleased.Task.WaitAsync(stop);
                        break;
                }

                return await ProcessRunner.RunAsync(spec, stop);
            }
        }, cancellationToken);

        /// <summary>확인 하나를 시작하게 하고 끝나기를 기다린다.</summary>
        public async Task CheckpointAsync()
        {
            start.Release();
            await taken.WaitAsync();
        }
    }
}
