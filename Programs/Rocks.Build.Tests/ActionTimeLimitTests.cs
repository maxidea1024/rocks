using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// action의 시간 제한(Docs/Design/UnityBuildPch.ko.md 13.1절)을 확인한다: 링크만 길고 CPU 시간의 합을 보지 않으며, 시간 초과는 action 종류·출력·까닭이 든
/// 실패이며, 실패한 실행은 출력과 기록을 남기지 않는다. 실제로 기다리지 않고 실행기에 넘어온 제한과 던진 예외로 본다.
/// </summary>
internal static class ActionTimeLimitTests
{
    private static readonly string[] OtherKinds = ["Compile", "Pch", "Ispc", "Archive"];

    public static async Task RunAsync(NativeBuildRequest request, string root)
    {
        string outputRoot = Directory.CreateDirectory(Path.Combine(root, "action-time-limit")).FullName;
        string input = Path.Combine(outputRoot, "input.txt");
        File.WriteAllText(input, "input");
        var store = new IncrementalStore(outputRoot);

        void Check(bool condition, string message)
        {
            if (!condition)
            {
                throw new InvalidOperationException(message);
            }
        }

        NativeAction Action(string kind) => new("time-limit-" + kind, "Fixture", kind, "fake",
            ["{OUTPUT0}"], [Path.Combine(outputRoot, kind + ".out")], [input], [], [], [], []);

        async Task<ProcessTimeLimit?> LimitOf(string kind)
        {
            ProcessTimeLimit? limit = null;
            var executed = await Executor.RunAsync(request, Action(kind), outputRoot, "fixture", store, CancellationToken.None, (spec, _) =>
            {
                limit = spec.TimeLimit;
                File.WriteAllText(spec.Arguments[0], "output");
                return Task.FromResult(new ProcessResult(0, "", ""));
            });
            Check(executed.Succeeded, $"The {kind} fixture action must succeed: {executed.StdErr}");
            return limit;
        }

        Check(await LimitOf("Link") is { Cpu: null } link && link.Base == TimeSpan.FromMinutes(20) && link.Maximum == TimeSpan.FromMinutes(60),
            "A link action must get the 20-minute limit without a CPU limit.");
        foreach (string kind in OtherKinds)
        {
            Check(await LimitOf(kind) is { } limit && limit.Base == TimeSpan.FromMinutes(5) && limit.Cpu == limit.Base && limit.Maximum == TimeSpan.FromMinutes(30), $"A {kind} action must keep the 5-minute limit.");
        }

        foreach (string kind in new[] { "Link", "Compile" })
        {
            NativeAction action = Action(kind);
            // 위에서 성공한 실행의 key다. 입력을 바꿔 다시 실행하게 하고, 시간 초과 뒤 입력을 되돌려 그 기록이 지워졌는지 본다.
            string key = action.Key("fixture", outputRoot, request.RootDirectory);
            Check(store.IsCurrent(action, key), "The successful run must leave a cache entry.");
            File.WriteAllText(input, "changed for " + kind);
            string staged = "";
            var expired = await Executor.RunAsync(request, action, outputRoot, "fixture", store, CancellationToken.None, (spec, _) =>
            {
                staged = spec.Arguments[0];
                File.WriteAllText(staged, "partial");
                throw new TimeoutException("Process/pipe deadline expired: fake");
            });
            File.WriteAllText(input, "input");
            Check(!expired.Succeeded && expired.Executed && expired.StdErr.Contains($"{kind} action for {action.Outputs[0]}", StringComparison.Ordinal) &&
                expired.StdErr.Contains("deadline expired: fake", StringComparison.Ordinal),
                "A timeout must fail the action and name its kind, output and reason: " + expired.StdErr);
            Check(File.ReadAllText(action.Outputs[0]) == "output" && !store.IsCurrent(action, key),
                "A timed out action must keep the previous output and drop its cache entry.");
            Check(staged.Length != 0 && !Directory.Exists(Path.GetDirectoryName(staged)),
                "A timed out action must delete its staging directory.");

            var unfinished = await Executor.RunAsync(request, action, outputRoot, "fixture", store, CancellationToken.None,
                (_, _) => throw new ProcessCleanupException("child still running", new TimeoutException("deadline expired")));
            Check(!unfinished.Succeeded && unfinished.StdErr.Contains($"{kind} action for {action.Outputs[0]}", StringComparison.Ordinal) &&
                unfinished.StdErr.Contains("child still running", StringComparison.Ordinal) && unfinished.StdErr.Contains(".native-tmp", StringComparison.Ordinal),
                "A timeout with a live child must name the action and the retained directory: " + unfinished.StdErr);
        }
    }
}
