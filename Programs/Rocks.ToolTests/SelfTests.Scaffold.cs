using System.Text.Json;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// self 시험 중 모듈 scaffold(ScaffoldService)와 빌드 증거(BuildEvidence) 시험이다.
internal static partial class SelfTests
{
    // scaffold 시험(Scaffold.*)과 증거 시험(Evidence.*)을 원래 순서로 등록한다.
    private static void RegisterScaffold(TestSuite suite, Options options)
    {
        suite.Add("Scaffold.PlanApplyValidatePreservesPlanAndRejectsOverwrite", () =>
        {
            using TemporaryDirectory temporary = new();
            string plan = temporary.FilePath("plan.json");
            var created = ScaffoldService.PlanModule(options.Root, "Example", temporary.Root, plan);
            byte[] original = File.ReadAllBytes(plan);
            ScaffoldService.Apply(plan);
            ScaffoldService.ValidateOutput(plan);
            Verify.That(File.ReadAllBytes(plan).AsSpan().SequenceEqual(original), "apply/validate changed the reviewed plan");
            Verify.That(File.Exists(Path.Combine(created.Target, "Example.cpp")), "module source missing");
            Verify.Throws<IOException>(() => ScaffoldService.Apply(plan));
            Verify.Throws<IOException>(() => ScaffoldService.PlanModule(options.Root, "Other", temporary.Root, plan));
            Verify.That(!Directory.EnumerateDirectories(temporary.Root, "*.stage-*").Any(), "owned staging directory leaked");
        });
        suite.Add("Scaffold.TraversalCollisionsAndHashTamperAreRejected", () =>
        {
            using TemporaryDirectory temporary = new();
            var original = ScaffoldService.PlanModule(options.Root, "Safe", temporary.Root, temporary.FilePath("plan.json"));
            foreach (string relative in new[] { "../escape.txt", "/escape.txt", "a\\b.txt", "C:escape.txt", "./x", "a//x", "CON.txt", "a. ", "AUX", "a/../x" })
            {
                var modified = original with { Files = new(StringComparer.Ordinal) { [relative] = "escape" }, Hashes = new(StringComparer.Ordinal) { [relative] = Hash("escape") } };
                Verify.Throws<InvalidDataException>(() => ScaffoldService.ValidatePlan(modified));
            }

            var changed = original with { Files = new(original.Files, StringComparer.Ordinal) };
            changed.Files[changed.Files.Keys.First()] += "tamper";
            Verify.Throws<InvalidDataException>(() => ScaffoldService.ValidatePlan(changed));
            var collision = original with { Files = new() { ["a"] = "", ["a/b"] = "" }, Hashes = new() { ["a"] = Hash(""), ["a/b"] = Hash("") } };
            Verify.Throws<InvalidDataException>(() => ScaffoldService.ValidatePlan(collision));
            Verify.That(!Directory.Exists(original.Target), "invalid plan created output");
        });
        suite.Add("Scaffold.MalformedJsonAndOutputMismatchAreRejected", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("duplicate.json", "{\"schema\":1,\"schema\":1}");
            Verify.Throws<InvalidDataException>(() => ScaffoldService.ReadPlan(temporary.FilePath("duplicate.json")));
            var plan = ScaffoldService.PlanModule(options.Root, "Example", temporary.Root, temporary.FilePath("plan.json"));
            ScaffoldService.Apply(temporary.FilePath("plan.json"));
            File.AppendAllText(Path.Combine(plan.Target, "Example.cpp"), "modified\n");
            Verify.Throws<InvalidDataException>(() => ScaffoldService.ValidateOutput(temporary.FilePath("plan.json")));
        });
        suite.Add("Scaffold.FailedStagingDoesNotPublishOrLeak", () =>
        {
            using TemporaryDirectory temporary = new();
            var original = ScaffoldService.PlanModule(options.Root, "Example", temporary.Root, temporary.FilePath("original.json"));
            string oversizedName = new('x', 300);
            var failed = original with { Files = new() { [oversizedName] = "value" }, Hashes = new() { [oversizedName] = Hash("value") } };
            temporary.Write("failed.json", JsonSerializer.Serialize(failed, Json));
            Verify.Throws<IOException>(() => ScaffoldService.Apply(temporary.FilePath("failed.json")));
            Verify.That(!Directory.Exists(original.Target), "failed staging published target");
            Verify.That(!Directory.EnumerateDirectories(temporary.Root, "*.stage-*").Any(), "failed staging leaked directory");
        });
        suite.Add("Scaffold.CliUsesCSharpEntryPoint", async () =>
        {
            using TemporaryDirectory temporary = new();
            string plan = temporary.FilePath("cli.json");
            var created = await ProcessRunner.RunAsync(SelfProcess.Command(["scaffold", "plan", "--root", options.Root,
                "--name", "CliExample", "--output", temporary.Root, "--plan", plan], options.Root));
            Verify.Equal(0, created.ExitCode, created.StdErr);
            Verify.Equal(0, (await ProcessRunner.RunAsync(SelfProcess.Command(["scaffold", "apply", "--plan", plan], options.Root))).ExitCode, "CLI apply");
            Verify.Equal(0, (await ProcessRunner.RunAsync(SelfProcess.Command(["scaffold", "validate", "--plan", plan], options.Root))).ExitCode, "CLI validate");
        });
        suite.Add("Evidence.SnapshotTracksInputContentAndExcludesGeneratedFiles", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "before\n");
            temporary.Write("Templates/Game/Source/Main.cpp", "template\n");
            var initial = SourceSnapshot.Capture(temporary.Root);
            temporary.Write("out/ignored.json", "generated\n");
            temporary.Write("Programs/Tool/bin/ignored.dll", "generated\n");
            temporary.Write("Build/Cache/ignored", "cache\n");
            Verify.Equal(initial, SourceSnapshot.Capture(temporary.Root), "generated artifact altered input digest");
            temporary.Write("Engine/source.h", "after\n");
            Verify.That(initial != SourceSnapshot.Capture(temporary.Root), "changed source content escaped snapshot");
        });
        suite.Add("Evidence.Exit17AndUnknownGitAreNeverSuccess", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "input\n");
            var evidence = await BuildEvidence.StartAsync(temporary.Root, "negative/exit17");
            var child = await evidence.RunAsync(SelfProcess.Command(["child", "--exit-code", "17"], temporary.Root));
            Verify.Equal(17, child.ExitCode, "child exit");
            var report = await evidence.FinishAsync();
            Verify.Equal("FAIL", report.Status, "failed step status without caller error");
            Verify.Equal(17, report.Steps[0].ExitCode, "failure provenance");
            Verify.Equal("NOT RUN", report.TestsStatus, "tests were not executed");
            Verify.That(report.GitAfter?.Dirty is null && !report.RunnerReportCurrent, "unknown Git/stale report claimed clean/current");
            Verify.That(File.Exists(evidence.EvidencePath), "failure evidence missing");
        });
        suite.Add("Evidence.SourceMutationProducesPersistedFailure", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "before\n");
            var evidence = await BuildEvidence.StartAsync(temporary.Root, "mutation");
            temporary.Write("Engine/source.h", "after\n");
            var report = await evidence.FinishAsync();
            Verify.That(report.Status == "FAIL" && !report.SourceStableDuringRun, "source mutation passed evidence");
            using JsonDocument persisted = JsonDocument.Parse(File.ReadAllText(evidence.EvidencePath));
            Verify.Equal("FAIL", persisted.RootElement.GetProperty("status").GetString(), "persisted status");
        });
        suite.Add("Evidence.KeepsTheGitStatusOfItsStart", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "before\n");
            temporary.Write("Engine/새 파일.h", "input\n");
            ProcessResult created = await ProcessRunner.RunAsync(new("git", ["init", "--quiet", temporary.Root], temporary.Root, Timeout: TimeSpan.FromSeconds(30)));
            Verify.Equal(0, created.ExitCode, "git init: " + created.StdErr);
            var phases = new BuildPhases();
            BuildEvidence evidence = await BuildEvidence.StartAsync(temporary.Root, "git", phases: phases);
            evidence.Phases = phases;
            phases.RecordTo(evidence);
            string[] entries = [.. GitStatus.Parse(evidence.GitStatusAtStart!).Select(entry => $"{entry.Staged}{entry.Unstaged} {entry.Path}")];
            // 출력(out/)은 이 저장소가 무시하지 않으므로 증거 파일도 나온다.
            Verify.That(entries.Contains("?? Engine/source.h") && entries.Contains("?? Engine/새 파일.h"), "Status at the start: " + string.Join(", ", entries));
            temporary.Write("Engine/later.h", "after\n");
            BuildEvidenceDocument report = await evidence.FinishAsync();
            // 시작할 때의 상태를 다시 쓰더라도 도중에 생기거나 바뀐 소스는 놓치지 않는다.
            Verify.That(report.Status == "FAIL" && !report.SourceStableDuringRun, "A source changed during the build must fail the evidence");
            Verify.That(!report.GitBefore.DirtyEntries.Contains("?? Engine/later.h") && report.GitAfter!.DirtyEntries.Contains("?? Engine/later.h") &&
                report.GitAfter.DirtyEntries.Contains("?? Engine/새 파일.h"), "Git is asked again at the end: " + string.Join(", ", report.GitAfter!.DirtyEntries));
            Verify.Equal("prepare.source-snapshot.files, prepare.source-snapshot.hashes, prepare.source-snapshot.git, finish.source-snapshot.files, " +
                "finish.source-snapshot.hashes, finish.source-snapshot.git", string.Join(", ", report.Steps.Select(step => step.Name)), "Snapshot phases");
        });
        suite.Add("Evidence.ChainedBuildsReuseTheGitStatusOfTheSameSources", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "before\n");
            await GitAsync("init", "--quiet");
            await GitAsync("add", "Engine/source.h");
            await GitAsync("-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "--no-gpg-sign", "-m", "first");
            temporary.Write("Engine/source.h", "working copy\n");
            BuildEvidence main = await BuildEvidence.StartAsync(temporary.Root, "main");
            var chain = new EvidenceSnapshotChain { Latest = main.AtStart };

            // 소스와 HEAD가 그대로면 첫 빌드는 바깥 빌드의 시작, 둘째 빌드는 첫 빌드의 끝의 상태를 쓴다. 소스는 시작과 끝에 모두 훑는다.
            string? previousStatus = main.GitStatusAtStart;
            foreach (string preset in new[] { "first", "second" })
            {
                var phases = new BuildPhases();
                BuildEvidence evidence = await BuildEvidence.StartAsync(temporary.Root, preset, phases: phases, chain: chain);
                evidence.Phases = phases;
                phases.RecordTo(evidence);
                Verify.Equal(previousStatus, evidence.GitStatusAtStart, preset + ": git status at the start");
                BuildEvidenceDocument report = await evidence.FinishAsync();
                Verify.That(report.Status == "PASS" && report.GitBeforeFromPreviousBuild && report.GitAfterFromStart, preset + ": " + report.Error);
                Verify.That(report.Steps.Any(step => step.Name == "prepare.source-snapshot.files"), preset + ": the sources are scanned at the start");
                previousStatus = chain.Latest!.GitStatus;
            }

            // 내용은 그대로 두고 커밋하면 작업 파일이 아니게 된다. 옛 상태를 쓰면 안 된다.
            await GitAsync("add", "Engine/source.h");
            await GitAsync("-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "--no-gpg-sign", "-m", "second");
            BuildEvidence committed = await BuildEvidence.StartAsync(temporary.Root, "committed", chain: chain);
            Verify.That(!committed.GitStatusAtStart!.Contains("source.h", StringComparison.Ordinal), "A commit refreshes the status");
            Verify.That(!(await committed.FinishAsync()).GitBeforeFromPreviousBuild, "A new HEAD asks git again");

            // 두 빌드 사이에 고친 소스는 다음 빌드의 시작에 들어간다.
            temporary.Write("Engine/source.h", "edited between builds\n");
            BuildEvidence edited = await BuildEvidence.StartAsync(temporary.Root, "edited", chain: chain);
            Verify.That(edited.GitStatusAtStart!.Contains("source.h", StringComparison.Ordinal), "A changed source refreshes the status");
            BuildEvidenceDocument editedReport = await edited.FinishAsync();
            Verify.That(editedReport.Status == "PASS" && !editedReport.GitBeforeFromPreviousBuild, "A changed source asks git again");

            // 도중에 커밋하면 끝에 다시 묻는다.
            BuildEvidence committing = await BuildEvidence.StartAsync(temporary.Root, "committing", chain: chain);
            await GitAsync("add", "Engine/source.h");
            await GitAsync("-c", "user.name=test", "-c", "user.email=test@example.invalid", "commit", "--quiet", "--no-gpg-sign", "-m", "third");
            BuildEvidenceDocument committingReport = await committing.FinishAsync();
            Verify.That(committingReport.GitBeforeFromPreviousBuild && !committingReport.GitAfterFromStart &&
                !chain.Latest!.GitStatus!.Contains("source.h", StringComparison.Ordinal), "A commit during the build asks git at the end");
            BuildEvidenceDocument mainReport = await main.FinishAsync();
            Verify.That(mainReport.Status == "FAIL" && !mainReport.GitAfterFromStart, "The outer build still sees the edit and asks git at the end");

            // 다른 저장소의 snapshot은 받지 않는다.
            using TemporaryDirectory other = new();
            other.Write("Engine/source.h", "other\n");
            await Verify.ThrowsAsync<ArgumentException>(async () => { await BuildEvidence.StartAsync(other.Root, "other", chain: chain); });

            async Task GitAsync(params string[] arguments)
            {
                ProcessResult result = await ProcessRunner.RunAsync(new("git", ["-C", temporary.Root, .. arguments], temporary.Root, Timeout: TimeSpan.FromSeconds(30)));
                Verify.Equal(0, result.ExitCode, "git " + arguments[0] + ": " + result.StdErr);
            }
        });
        suite.Add("Evidence.ChainedBuildsNeverMissAnEdit", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "A\n");
            BuildEvidence main = await BuildEvidence.StartAsync(temporary.Root, "main");
            var chain = new EvidenceSnapshotChain { Latest = main.AtStart };

            // 도는 도중에 고친 소스는 그 빌드가 잡는다.
            BuildEvidence edited = await BuildEvidence.StartAsync(temporary.Root, "edited", chain: chain);
            temporary.Write("Engine/source.h", "B\n");
            BuildEvidenceDocument report = await edited.FinishAsync();
            Verify.That(report.Status == "FAIL" && !report.SourceStableDuringRun && !report.GitAfterFromStart, "An edit during a chained build");

            // 앞 빌드가 끝난 뒤에 고치고 이 빌드의 도중에 되돌린 것도 잡는다. 앞 빌드의 끝을 시작으로 삼으면 놓친다.
            temporary.Write("Engine/source.h", "C\n");
            BuildEvidence reverted = await BuildEvidence.StartAsync(temporary.Root, "reverted", chain: chain);
            temporary.Write("Engine/source.h", "B\n");
            report = await reverted.FinishAsync();
            Verify.That(report.Status == "FAIL" && !report.SourceStableDuringRun, "An edit before the start that is undone during the build");

            // 실패로 끝난 빌드가 남기는 것은 끝에 새로 찍은 것이다.
            BuildEvidence failed = await BuildEvidence.StartAsync(temporary.Root, "failed", chain: chain);
            Verify.Equal("FAIL", (await failed.FinishAsync("compile failed")).Status, "A failed build");
            Verify.Equal(SourceSnapshot.Capture(temporary.Root), chain.Latest!.Source, "A failed build leaves the sources of its end");

            // 끝내지 못하고 끊긴 빌드와 끝에 소스를 읽지 못한 빌드는 아무것도 남기지 않는다.
            _ = await BuildEvidence.StartAsync(temporary.Root, "interrupted", chain: chain);
            Verify.That(chain.Latest is null, "An interrupted build leaves no snapshot");
            BuildEvidence unreadable = await BuildEvidence.StartAsync(temporary.Root, "unreadable", chain: chain);
            temporary.Write("Engine/locked.h", "locked\n");
            using (new FileStream(temporary.FilePath("Engine/locked.h"), FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                report = await unreadable.FinishAsync();
            }

            Verify.That(report.Status == "FAIL" && report.SourceAfter is null && chain.Latest is null, "An unreadable end leaves no snapshot: " + report.Error);
            BuildEvidence next = await BuildEvidence.StartAsync(temporary.Root, "next", chain: chain);
            report = await next.FinishAsync();
            Verify.That(report.Status == "PASS" && !report.GitBeforeFromPreviousBuild, "The next build asks git itself");
        });
        suite.Add("GitStatus.ParsesRenamesAndRejectsBrokenEntries", () =>
        {
            Verify.That(GitStatus.Parse("").Count == 0, "Empty status");
            Verify.That(GitStatus.Parse("R  새 이름.h\0옛 이름.h\0 M a b.cpp\0").SequenceEqual(
                [new('R', ' ', "새 이름.h", "옛 이름.h"), new(' ', 'M', "a b.cpp", null)]), "Renamed and modified entries");
            foreach (string broken in new[] { "M\0", "XYZ\0", "R  only-new.h\0" })
            {
                Verify.Throws<InvalidDataException>(() => GitStatus.Parse(broken));
            }
        });
        suite.Add("Evidence.StaleMissingAndFailingReportsCannotPass", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "input\n");
            foreach (string mode in new[] { "missing", "stale", "malformed", "failed", "inconsistent" })
            {
                var evidence = await BuildEvidence.StartAsync(temporary.Root, mode);
                evidence.BeginTests();
                string reportPath = Path.Combine(evidence.OutputDirectory, "foundation-report.json");
                if (mode != "missing")
                {
                    Directory.CreateDirectory(evidence.OutputDirectory);
                    File.WriteAllText(reportPath, mode == "malformed" ? "{" :
                        JsonSerializer.Serialize(new
                        {
                            failures = mode == "failed" ? 1 : 0,
                            tests = new[] { new { name = "case", status = mode is "failed" or "inconsistent" ? "FAIL" : "PASS" } }
                        }));
                    if (mode == "stale")
                    {
                        File.SetLastWriteTimeUtc(reportPath, DateTime.UnixEpoch.AddYears(30));
                    }
                }

                evidence.RecordStep("tests", ["native"], 0, TimeSpan.Zero, tests: true);
                var report = await evidence.FinishAsync();
                Verify.Equal("FAIL", report.Status, mode + " evidence status");
                if (mode is "missing" or "stale" or "malformed")
                {
                    Verify.That(!report.RunnerReportCurrent, "invalid report current");
                }
            }
        });
        suite.Add("Evidence.SnapshotFailureDoesNotKeepOldPass", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "input\n");
            string evidencePath = temporary.FilePath("out/current/build-evidence.json");
            Directory.CreateDirectory(Path.GetDirectoryName(evidencePath)!);
            File.WriteAllText(evidencePath, "{\"status\":\"PASS\"}");
            using (var locked = new FileStream(temporary.FilePath("Engine/source.h"), FileMode.Open, FileAccess.ReadWrite, FileShare.None))
            {
                await Verify.ThrowsAsync<IOException>(async () => { await BuildEvidence.StartAsync(temporary.Root, "current"); });
            }

            using var evidence = JsonDocument.Parse(File.ReadAllText(evidencePath));
            Verify.Equal("RUNNING", evidence.RootElement.GetProperty("status").GetString(), "snapshot failure left old PASS");
        });
        suite.Add("Evidence.CurrentPassingReportAndLifecycleGuards", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "input\n");
            string evidencePath = temporary.FilePath("out/current/build-evidence.json");
            Directory.CreateDirectory(Path.GetDirectoryName(evidencePath)!);
            File.WriteAllText(evidencePath, "{\"status\":\"PASS\"}");
            var evidence = await BuildEvidence.StartAsync(temporary.Root, "current");
            using (var running = JsonDocument.Parse(File.ReadAllText(evidencePath)))
            {
                Verify.Equal("RUNNING", running.RootElement.GetProperty("status").GetString(), "previous PASS retained on start");
            }

            evidence.SetConfiguration("Debug", "FoundationTests", null, "test-compiler", "fixture-version");
            Directory.CreateDirectory(evidence.OutputDirectory);
            string reportPath = Path.Combine(evidence.OutputDirectory, "foundation-report.json");
            File.WriteAllText(reportPath, "old report");
            evidence.BeginTests(reportPath);
            Verify.That(!File.Exists(reportPath), "old report was not removed before test execution");
            File.WriteAllText(reportPath, "{\"failures\":0,\"tests\":[{\"name\":\"probe\",\"status\":\"PASS\"}]}");
            evidence.RecordStep("tests", ["native"], 0, TimeSpan.FromMilliseconds(1), tests: true);
            var report = await evidence.FinishAsync();
            Verify.That(report.Status == "PASS" && report.RunnerReportCurrent && report.RunnerReportSha256?.Length == 64, "valid current report did not pass");
            using (var completed = JsonDocument.Parse(File.ReadAllText(evidencePath)))
            {
                Verify.Equal("PASS", completed.RootElement.GetProperty("status").GetString(), "final evidence was not published");
            }

            Verify.Throws<InvalidOperationException>(() => evidence.RecordStep("late", [], 0, TimeSpan.Zero));
            Verify.Throws<InvalidOperationException>(() => evidence.BeginTests());
            await Verify.ThrowsAsync<InvalidOperationException>(async () => { await evidence.FinishAsync(); });
        });
        suite.Add("Evidence.UnownedOutputPathsAreRejected", async () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Engine/source.h", "input\n");
            await Verify.ThrowsAsync<ArgumentException>(async () => { await BuildEvidence.StartAsync(temporary.Root, "../escape"); });
            var evidence = await BuildEvidence.StartAsync(temporary.Root, "safe");
            Verify.Throws<ArgumentException>(() => evidence.BeginTests(temporary.FilePath("outside.json")));
            Verify.That(!File.Exists(temporary.FilePath("outside.json")), "outside report was created");
        });
    }
}
