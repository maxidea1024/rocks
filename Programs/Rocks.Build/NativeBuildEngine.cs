using System.Runtime.CompilerServices;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 한 output directory의 writer는 프로세스 간 lock으로 직렬화한다. caller는 호출 동안 request의
/// collection을 변경하지 않는다. CMake/Python을 실행하지 않으며 성공한 action만 cache에 기록한다.
/// </summary>
public sealed class NativeBuildEngine
{
    // 빌드 도중 바로 알리는 include 소유 위반의 최대 줄 수다(전체는 빌드 끝에 나온다).
    private const int MaxAnnouncedViolations = 10;

    public async Task<NativeBuildResult> BuildAsync(NativeBuildRequest request,
        CancellationToken cancellationToken = default)
    {
        // 단계별 벽시계 시간이다(빌드 증거 native.* — Docs/Design/ReflectionHeaderParser.ko.md HP7c, no-op 빌드의 고정 비용을 재려고).
        var phases = new List<NativeBuildPhase>();
        DateTime invoked = DateTime.UtcNow;
        long phaseStart = System.Diagnostics.Stopwatch.GetTimestamp();
        void Phase(string name)
        {
            long now = System.Diagnostics.Stopwatch.GetTimestamp();
            phases.Add(new NativeBuildPhase(name, System.Diagnostics.Stopwatch.GetElapsedTime(phaseStart, now)));
            phaseStart = now;
        }

        // 루트는 절대 경로만 받는다(상대 경로를 어느 기준으로 풀지 — 작업 디렉터리·소스 루트 — 가 단계마다 달라지지 않게).
        InputValidation.RequireAbsoluteRoots(request);
        // IDE 계획 모드는 action을 세우지 않는다(IdePlanner.Plan만 쓴다, Docs/Design/ProjectFiles.ko.md 8.1절).
        if (request.PlanMode != NativePlanMode.Build)
        {
            throw new ArgumentException("BuildAsync accepts PlanMode Build only; IDE plans go through IdePlanner.Plan.");
        }

        string root = Path.GetFullPath(request.RootDirectory);
        request = request with
        {
            RootDirectory = root,
            OutputDirectory = Path.GetFullPath(request.OutputDirectory),
            SdkDirectory = request.SdkDirectory is null ? null : Path.GetFullPath(request.SdkDirectory)
        };
        InputValidation.Validate(request);
        // 경로를 디스크에 있는 철자로 맞춘다(Docs/Design/UnityBuildPch.ko.md 4.4절). 같은 트리를 c:\와 C:\처럼 철자만 다르게 실행해도
        // 인자·action key·compile DB·도구 빌드 ID가 같다. 검증은 받은 그대로의 요청으로 먼저 한다.
        request = PathSpelling.OnDisk(request);
        // ISPC 컴파일러는 빌드 대상에서 닿는 모듈에 ISPC 원본이 있을 때만 찾는다(Docs/Design/BuildTargets 3.12절 BD45 — 그 밖의 빌드는
        // ISPC 없이 된다). 찾지 못하거나 버전이 다르면 설치 명령을 담은 오류다.
        if (request.Ispc is null && request.Modules.Any(module => module.IspcSources.Count != 0))
        {
            // 정확히 같은 이름의 중복은 액션 그래프가 알린다(여기서는 첫 모듈만 본다).
            var byName = new Dictionary<string, NativeModuleInput>(StringComparer.OrdinalIgnoreCase);
            foreach (NativeModuleInput module in request.Modules)
            {
                byName.TryAdd(module.Name, module);
            }

            HashSet<string> reached = LinkClosure.Reachable(request.Targets.Count == 0 ? byName.Keys : request.Targets, byName);
            if (byName.Values.Any(module => module.IspcSources.Count != 0 && reached.Contains(module.Name)))
            {
                request = request with { Ispc = await IspcTools.DiscoverAsync(request.RootDirectory, request.Toolchain.Environment, cancellationToken) };
            }
        }

        Directory.CreateDirectory(request.OutputDirectory);
        Phase("validate");
        await using var outputLock = await AcquireOutputLockAsync(request.OutputDirectory, cancellationToken);
        Phase("lock");
        // 실행 파일마다 모듈 표 TU를 생성 소스로 더한다(Docs/Design/ModuleLoader 3.2절). 아래에서 규칙 생성 TU와 함께 쓴다.
        request = ModuleTables.Add(request);
        // 규칙이 만든 생성 번역 단위(도구 표 등)를 먼저 쓴다. 그 뒤의 BuildInfo·액션 그래프는 이것을 보통 소스로 본다.
        request = GeneratedSources.Write(request);
        // 계획 두 단계(Docs/Design/ReflectionFoundations.ko.md 8.1절): BuildInfo 정의 TU를 만들어 실행 파일 소스에 더한 뒤 액션
        // 그래프를 세운다. 첫 InputSnapshot은 Prepare가 읽은 값의 메모로 만들어 마지막 비교가 Prepare 읽기부터 빌드 끝까지를
        // 덮는다. 계획(ActionGraph)도 소스를 읽어 묶음과 PCH를 정하므로 Prepare는 그 소스를 계획보다 먼저 메모에 읽어 둔다.
        // 작업 파일 집합(Docs/Design/UnityBuildPch.ko.md 7.1절)은 계획을 세우기 전에 한 번 구한다. git이 끝날 때까지 기다리고 실패는
        // 빌드 오류다(시간으로 포기해 빈 집합으로 진행하면 같은 입력에서 다른 묶음 구성이 나온다).
        Phase("generated-sources");
        if (request.Unity && request.Adaptive && request.WorkingSet is null)
        {
            request = request with
            {
                WorkingSet = SourceWorkingSet.WithoutOutputs(await SourceWorkingSet.QueryAsync(request.RootDirectory, request.Toolchain.Environment,
                    cancellationToken, status: request.WorkingCopyStatus), request.OutputDirectory)
            };
        }

        Phase("working-set");
        BuildInfoPreparation prepared = BuildInfoGenerator.Prepare(request, Phase);
        request = prepared.Request;
        NativePlan plan = prepared.Plan;
        Phase("action-graph");
        // 묶음 파일을 쓴다(Docs/Design/UnityBuildPch.ko.md 6.3절 — 출력 잠금 아래, 구성이 같으면 다시 쓰지 않는다). compile action의
        // 입력이므로 첫 InputSnapshot 전에 있어야 한다.
        foreach (UnityBatch batch in plan.UnityBatches)
        {
            AtomicFile.WriteIfChanged(batch.File, new System.Text.UTF8Encoding(false).GetBytes(batch.Content));
        }

        // 정의 헤더와 PCH stub 소스도 action의 입력이다(8.2·8.5절).
        foreach (PlannedFile file in plan.GeneratedFiles)
        {
            AtomicFile.WriteIfChanged(file.Path, new System.Text.UTF8Encoding(false).GetBytes(file.Content));
        }

        string compilationDatabase = CompilationDatabase.Write(request.OutputDirectory, request.RootDirectory, plan);
        Phase("plan-files");
        if (request.PlanOnly)
        {
            // 계획만: 생성 TU·묶음 파일·compile DB는 위에서 썼다. action과 증분 기록은 건드리지 않는다. 확실한 include 소유 위반은
            // 정식 빌드와 같이 실패다(Docs/Design/BuildTargets 3.5절 BS1c). 파일은 이미 썼으므로 실패한 계획의 compile DB도 쓸 수 있다.
            var planOwnership = new IncludeOwnership(request, plan.Actions);
            var planInputs = new BuildInputs(request.RootDirectory, request.OutputDirectory, request.Toolchain, plan);
            string? planFailure = planOwnership.Collect(new IncludePreflight(request, plan.Actions, planOwnership, planInputs).Run(cancellationToken: cancellationToken),
                new HashSet<string>(), false).Failure;
            Phase("include-preflight");
            string? planChanges = PchChanges.Describe(plan.Actions, planInputs, request.RootDirectory);
            Phase("pch-changes");
            return new NativeBuildResult
            {
                IdeCompiles = IdePlanner.Select(plan, request.OutputDirectory),
                Succeeded = planFailure is null,
                Failure = planFailure,
                ExecutedActions = 0,
                SkippedActions = 0,
                ModuleOutputs = plan.ModuleOutputs,
                Actions = [],
                CompilationDatabasePath = compilationDatabase,
                UnityDefineExcluded = plan.UnityDefineExcluded,
                UnityBatches = plan.UnityBatches.Count,
                PchActions = plan.Actions.Count(action => action.Kind == "Pch"),
                AdaptiveSeparated = plan.AdaptiveSeparated,
                Notices = planChanges is null ? plan.Notices : [.. plan.Notices, planChanges],
                PlanOnly = true,
                Phases = phases,
                ToolchainFingerprint = prepared.ToolchainFingerprint
            };
        }

        var store = new IncrementalStore(request.OutputDirectory);
        // 지난 실행의 include 소유 위반 보고는 실행 전에 지운다(이번 빌드가 검사 전에 실패해도 옛 보고가 남지 않는다 — BS1b).
        File.Delete(Path.Combine(request.OutputDirectory, IncludeOwnership.ReportFileName));
        Phase("store");
        string toolchainKey = Fingerprints.Toolchain(request.Toolchain);
        Phase("toolchain-key");
        string initialInputs = InputSnapshot(request, plan, prepared.Digests);
        // 나란히 도는 다른 빌드가 방금 읽은 입력을 다시 읽지 않게 바로 저장한다(Docs/Design/UnityBuildPch.ko.md 4.8절).
        FileHashCache.BuildInputs.Share();
        Phase("input-snapshot");
        // 이름 목록은 컴파일을 시작하기 전의 것이어야 한다(Docs/Design/BuildReuse 10.4절).
        IncludeCheck? includes = IncludeCheck.Start(request.IncludeCheck, plan, request.Toolchain, request.RootDirectory, request.OutputDirectory,
            // 커버리지 기록에는 정의 헤더의 줄 번호가 들고, 시간을 재는 빌드는 실제로 컴파일해야 한다(Docs/Design/BuildReuse 11.2절).
            request.Configuration == NativeConfiguration.Coverage || request.Timing || request.MeasureProcesses ? NativeModuleReuse.Off : request.ModuleReuse);
        Phase("include-inventory");
        // 입력 메모는 첫 InputSnapshot이 읽은 값에서 시작한다(같은 파일을 action마다 다시 읽지 않는다 — BuildInputs).
        var inputs = new BuildInputs(request.RootDirectory, request.OutputDirectory, request.Toolchain, plan, prepared.Digests, request.InputMemo) { Includes = includes };
        CompileStoreSession? shared = CompileStoreSession.Start(request, plan, toolchainKey, inputs, request.CompileStoreHooks);
        // 다시 컴파일할 소스의 include 소유 위반을 컴파일 전에 찾는다(Docs/Design/BuildTargets 3.5절 BS1c). 있으면 컴파일을 시작하지 않는다.
        CompileFreshness freshness = CompileFreshness.Of(plan.Actions, toolchainKey, store, inputs, request.MaxParallelism, cancellationToken);
        Phase("compile-freshness");
        if (PchChanges.Describe(plan.Actions, inputs, request.RootDirectory) is string pchChanges)
        {
            Console.WriteLine(pchChanges);
        }

        Phase("pch-changes");
        var ownership = new IncludeOwnership(request, plan.Actions);
        IReadOnlyList<IncludeOwnership.Violation> early = new IncludePreflight(request, plan.Actions, ownership, inputs)
            .Run(action => !freshness.IsCurrent(action), cancellationToken);
        Phase("include-preflight");
        if (plan.Actions.Any(action => !freshness.IsCurrent(action)))
        {
            await Fingerprints.WaitPastClockStepAsync(invoked, cancellationToken);
        }

        int announced = 0;
        var tasks = new Dictionary<string, Task<NativeActionResult>>(StringComparer.Ordinal);
        var slots = new ActionSlots(request.MaxParallelism);
        // 강제로 꺼진 빌드도 끝낸 액션을 잃지 않게, 확인한 기록을 도는 중에 남긴다(Docs/Design/UnityBuildPch.ko.md 4.5절).
        var checkpoints = new RecordCheckpoints(store, InputsUnchanged, shared?.WithProgress(Console.WriteLine));
        // 공개 헤더 검사는 다른 액션이 기다리지 않을 때만 돈다(Docs/Design/BuildTargets 3.5절 BS1d). 실행 파일이 먼저 나와 시험을 일찍 시작할 수
        // 있다. 검사에 기대는 액션은 없으므로 나머지를 먼저 시작해도 선행 액션이 빠지지 않는다.
        HashSet<string> headerChecks = request.Modules.Where(module => module.PublicHeaderCheckOf is not null).Select(module => module.Name)
            .ToHashSet(StringComparer.OrdinalIgnoreCase);
        ILookup<bool, NativeAction> byDeferral = plan.Actions.ToLookup(action => headerChecks.Contains(action.Module));
        // 미루지 않은 액션마다 아직 끝나지 않은 선행 액션 수다. 0이 되면 그 액션이 곧 자리를 기다린다(ActionSlots.Expect).
        Dictionary<string, StrongBox<int>> unfinished = byDeferral[false].Where(action => action.Dependencies.Count != 0)
            .ToDictionary(action => action.Id, action => new StrongBox<int>(action.Dependencies.Distinct(StringComparer.Ordinal).Count()), StringComparer.Ordinal);
        ILookup<string, StrongBox<int>> followers = byDeferral[false]
            .SelectMany(action => action.Dependencies.Distinct(StringComparer.Ordinal).Select(id => (Dependency: id, Action: action.Id)))
            .ToLookup(edge => edge.Dependency, edge => unfinished[edge.Action], StringComparer.Ordinal);
        foreach (NativeAction action in byDeferral[false])
        {
            Start(action, deferred: false);
        }

        Task<NativeActionResult>[] others = [.. tasks.Values];
        foreach (NativeAction action in byDeferral[true])
        {
            Start(action, deferred: true);
        }

        Task announceTargets = AnnounceTargetsAsync();
        using var stopCheckpoints = new CancellationTokenSource();
        Task checkpointing = checkpoints.RunAsync(request.Checkpoints, stopCheckpoints.Token);

        NativeActionResult[] results;
        bool stable = false;
        bool finished = false;
        try
        {
            results = await Task.WhenAll(tasks.Values);
            await announceTargets;
            finished = true;
        }
        finally
        {
            stopCheckpoints.Cancel();
            await checkpointing;
            Phase("actions");
            // 취소/예외에서도 입력 변경을 검사한다. 변화 중 생성된 산출물은 다음 실행에서 hit이
            // 되면 안 되므로 완료된 action의 cache entry를 제거한다. 도는 중의 확인을 통과한 기록은 남긴다.
            try
            {
                stable = !checkpoints.InputsChanged && InputsUnchanged(CancellationToken.None);
            }
            catch (IOException)
            {
                stable = false;
            }

            if (!stable)
            {
                foreach (var task in tasks.Values.Where(value => value.IsCompletedSuccessfully && (value.Result.Executed || value.Result.Restored) && !checkpoints.IsConfirmed(value.Result.Id)))
                {
                    store.Forget(task.Result.Id);
                }

                store.ForgetMigrated();
            }

            Phase("stability-check");
            store.DropOrphans(plan.Actions.Select(action => action.Id).ToHashSet(StringComparer.Ordinal));
            store.Save();
            Phase("save-records");
            if (!finished)
            {
                // 멈춘 빌드도 그때까지 견준 수를 남긴다.
                shared?.Announce();
            }
        }

        includes?.Announce(request.OutputDirectory, stable);
        if (shared is not null)
        {
            if (stable)
            {
                shared.Publish();
                Phase("compile-store");
            }

            shared.Announce();
        }

        bool succeeded = stable && results.All(value => value.Succeeded);
        string? moduleManifest = null;
        IReadOnlyList<string> notices = plan.Notices;
        string? ownershipFailure = null;
        if (stable)
        {
            // include 소유 모듈 검사(Docs/Design/BuildTargets 3.5절 BD11·BS1b): 끝난 컴파일 액션의 의존 기록은 이번 실행에서 게시됐거나 증분
            // 검증됐다. 위반은 빌드 실패이고, 다른 액션이 실패한 빌드도 끝난 액션의 위반을 함께 알린다. 공개 헤더 검사 기록으로 쓰지 않는 공개
            // 의존을 알리는 것은 모든 액션이 성공한 빌드만 한다.
            IncludeOwnership.Result checkedIncludes = ownership.Collect(early,
                results.Where(value => value.Succeeded).Select(value => value.Id).ToHashSet(StringComparer.Ordinal), succeeded);
            Phase("include-ownership");
            notices = [.. notices, .. checkedIncludes.Notices];
            ownershipFailure = checkedIncludes.Failure;
            succeeded = succeeded && ownershipFailure is null;
        }

        if (succeeded)
        {
            RemoveStaleOutputs(request, plan);
            Phase("stale-outputs");
            // Modular 타깃의 모듈 manifest는 링크가 모두 성공한 뒤에 쓴다(Docs/Design/BuildTargets 3.8절 BS8d1).
            moduleManifest = ModuleManifests.Write(request);
            Phase("module-manifest");
            // Modular Windows 공유 라이브러리의 export 수 진단(BS8d3)이다.
            (IReadOnlyDictionary<string, int> exportCounts, IReadOnlyList<string> unreadable) = ModularExports.Count(request);
            notices = [.. notices, .. ModularExports.Diagnose(exportCounts, unreadable: unreadable)];
            Phase("modular-exports");
            if (request.Timing)
            {
                TimingReport.Write(request, plan);
            }
        }
        // 도구 빌드 ID는 link가 성공한(실행했거나 재사용한) 실행 파일만 알린다. 입력이 바뀐 빌드는 어떤 ID도 확정하지 않는다.
        var toolBuildIds = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach ((string module, string id) in prepared.ToolBuildIds)
        {
            if (stable && ownershipFailure is null && results.Any(value => value.Kind == "Link" && value.Succeeded &&
                    string.Equals(value.Module, module, StringComparison.OrdinalIgnoreCase)))
            {
                toolBuildIds.Add(module, id);
            }
        }

        return new NativeBuildResult
        {
            IdeCompiles = IdePlanner.Select(plan, request.OutputDirectory),
            Succeeded = succeeded,
            ExecutedActions = results.Count(value => value.Executed),
            SkippedActions = results.Count(value => !value.Executed && value.Succeeded),
            RestoredActions = results.Count(value => value.Restored),
            CompileStore = shared?.Report,
            ModuleOutputs = plan.ModuleOutputs,
            Actions = results,
            CompilationDatabasePath = compilationDatabase,
            UnityDefineExcluded = plan.UnityDefineExcluded,
            UnityBatches = plan.UnityBatches.Count,
            PchActions = plan.Actions.Count(action => action.Kind == "Pch"),
            AdaptiveSeparated = plan.AdaptiveSeparated,
            Notices = notices,
            Failure = FailureText(),
            ToolchainFingerprint = prepared.ToolchainFingerprint,
            ToolBuildIds = toolBuildIds,
            ModuleManifestPath = moduleManifest,
            IncludeCheck = includes?.Report,
            ModuleReuse = includes?.Modules?.Report,
            Phases = phases
        };

        // 입력이 빌드 시작 때와 같은가다. 의존 기록에 적은 파일 가운데 InputSnapshot 밖의 것(header 디렉터리 밖으로 벗어난 include)도 다시 읽어
        // 대조한다.
        bool InputsUnchanged(CancellationToken stop) => toolchainKey == Fingerprints.Toolchain(request.Toolchain) &&
            initialInputs == InputSnapshot(request, plan, null, stop) && inputs.ChangedDependencies().Count == 0;

        // 실패 문구다. 사전 검사가 막은 빌드의 액션 실패는 그 결과일 뿐이라 위반만 적고, 그 밖에는 처음 실패한 액션 뒤에 위반을 붙인다.
        string? FailureText()
        {
            if (!stable)
            {
                return string.Join("\n", ["Source/toolchain inputs changed during the build.",
                    .. early.Take(IncludeOwnership.MaxReportedViolations).Select(violation => "Include ownership: " + violation.Text)]);
            }

            string? action = early.Count != 0 ? null : results.FirstOrDefault(value => !value.Succeeded)?.StdErr;
            return action is null ? ownershipFailure : ownershipFailure is null ? action : action.TrimEnd('\n') + "\n" + ownershipFailure;
        }

        // 끝난 컴파일의 위반을 바로 알린다(컴파일은 계속한다). 처음 몇 줄만 알리고 전체는 빌드 끝의 실패 문구와 보고 파일에 있다.
        void Announce(NativeAction action)
        {
            foreach (IncludeOwnership.Violation violation in ownership.Check(action))
            {
                if (Interlocked.Increment(ref announced) <= MaxAnnouncedViolations)
                {
                    Console.Error.WriteLine("Include ownership (the build will fail): " + violation.Text);
                }
            }
        }

        void Start(NativeAction action, bool deferred)
        {
            Task<NativeActionResult>[] predecessors = action.Dependencies.Select(id => tasks[id]).ToArray();
            tasks.Add(action.Id, RunAsync(action, predecessors, deferred));
        }

        // 헤더 검사만 남으면 실행 파일을 알린다. 빌드는 아직 끝나지 않았다(남은 검사, include 소유, 입력이 그대로인지의 확인).
        async Task AnnounceTargetsAsync()
        {
            NativeActionResult[] finished = await Task.WhenAll(others);
            int left = byDeferral[true].Count(action => action.Kind == "Compile" && !freshness.IsCurrent(action) && !tasks[action.Id].IsCompleted);
            string[] executables = [.. request.Modules.Where(module => module.Kind == NativeModuleKind.Executable && plan.ModuleOutputs.ContainsKey(module.Name))
                .Select(module => plan.ModuleOutputs[module.Name])];
            if (left != 0 && executables.Length != 0 && finished.All(value => value.Succeeded))
            {
                Console.WriteLine($"Native build: linked {string.Join(", ", executables)}; {left} public header check(s) remain, so the build has not passed yet.");
            }
        }

        async Task<NativeActionResult> RunAsync(NativeAction action, Task<NativeActionResult>[] dependencies, bool deferred)
        {
            // 마지막에 끝난 선행 액션이 이 액션을 자리 배분에 알려 둔다(아래 finally).
            bool expected = unfinished.ContainsKey(action.Id);
            bool holdsSlot = false;
            try
            {
                var completed = await Task.WhenAll(dependencies);
                cancellationToken.ThrowIfCancellationRequested();
                if (completed.Any(value => !value.Succeeded))
                {
                    return new(action.Id, action.Module, action.Kind, false, false, -1, "",
                        "A prerequisite action failed.", action.Outputs[0]);
                }

                // 의존 작업을 기다리는 동안 실행 슬롯을 보유하지 않아 작은 예산에서도 진척한다.
                Task slot = slots.AcquireAsync(deferred, expected, cancellationToken);
                expected = false;
                await slot;
                holdsSlot = true;
                // 사전 검사가 위반을 찾았거나 도는 중에 입력이 바뀐 빌드는 이미 실패다. 컴파일뿐 아니라 ISPC·archive·link도 실행하지 않는다.
                NativeActionResult result = freshness.IsCurrent(action) ? Executor.Current(action)
                    : early.Count != 0 ? Executor.NotRun(action, "Not run: the include ownership check failed first.")
                    : checkpoints.InputsChanged ? Executor.NotRun(action, "Not run: build inputs changed while the build was running.")
                    : await Executor.RunAsync(request, action, request.OutputDirectory, toolchainKey, store, cancellationToken, request.RunProcess, inputs: inputs, shared: shared);
                if (result.Succeeded)
                {
                    Announce(action);
                }

                return result;
            }
            finally
            {
                // 자리를 돌려주기 전에 알려야 미룬 액션이 그 틈에 자리를 가져가지 않는다. 실패·취소로 끝나도 알린다(받은 쪽이 거둔다).
                foreach (StrongBox<int> count in followers[action.Id])
                {
                    if (Interlocked.Decrement(ref count.Value) == 0)
                    {
                        slots.Expect();
                    }
                }

                if (expected)
                {
                    slots.Withdraw();
                }

                if (holdsSlot)
                {
                    slots.Release();
                }
            }
        }
    }

    // memo가 있으면 BuildInfo Prepare가 읽은 열거·digest를 쓴다(첫 snapshot). <out>/BuildInfo 아래 파일은 Prepare만 잠금 아래에서
    // 쓰는 생성 파일이라 빼고, 그 내용은 생성 TU 액션 key가 담는다.
    private static string InputSnapshot(NativeBuildRequest request, NativePlan plan, FileDigests? memo, CancellationToken cancellationToken = default)
    {
        string buildInfo = BuildInfoGenerator.DirectoryOf(request.OutputDirectory);
        bool Skip(string path) => Fingerprints.IsUnder(path, buildInfo);
        var produced = plan.Actions.SelectMany(value => value.Outputs).ToHashSet(NativeToolchains.PathComparer);
        string[] files = plan.Actions.SelectMany(value => value.Inputs.Concat(value.DeclaredInputs))
            .Where(value => !produced.Contains(value) && !Skip(value)).Distinct(NativeToolchains.PathComparer).Order(StringComparer.Ordinal).ToArray();
        string[] headers = plan.Actions.SelectMany(value => value.HeaderDirectories)
            .Distinct(NativeToolchains.PathComparer).Order(StringComparer.Ordinal).ToArray();
        return Fingerprints.Strings([Fingerprints.Paths(files, memo: memo, skip: Skip, cancellationToken: cancellationToken),
            Fingerprints.Paths(headers, true, request.OutputDirectory, request.RootDirectory, memo, Skip, cancellationToken)]);
    }

    // 빌드가 성공하면 이번 변형의 object 디렉터리(obj/<모듈>/<변형>)와 묶음 디렉터리(Unity/<모듈>)에서 이 계획이 만들지 않은 파일을
    // 지운다(Docs/Design/UnityBuildPch.ko.md 6.4절 — 낡은 묶음·object가 검사 도구와 디스크에 남지 않게). 다른 변형 디렉터리는 건드리지
    // 않는다. 변형 디렉터리를 쓰기 전 배치(obj/<모듈> 바로 아래의 object)의 파일도 지운다 — 어느 계획도 그 자리에 쓰지 않는다. 지우지
    // 못한 파일은 다음 성공한 빌드가 다시 시도한다(입력이 아니므로 빌드를 실패시키지 않는다).
    private static void RemoveStaleOutputs(NativeBuildRequest request, NativePlan plan)
    {
        var produced = plan.Actions.SelectMany(action => action.Outputs).ToHashSet(NativeToolchains.PathComparer);
        var batches = plan.UnityBatches.Select(batch => batch.File).ToHashSet(NativeToolchains.PathComparer);
        foreach ((string module, string directory) in plan.ObjectDirectories)
        {
            Remove(directory, produced, SearchOption.AllDirectories);
            Remove(Path.GetDirectoryName(directory)!, produced, SearchOption.TopDirectoryOnly);
            // ISPC 생성 헤더 디렉터리(<out>/Ispc/<모듈> — Docs/Design/BuildTargets 3.12절 BD48)에서 이번 계획이 만들지 않은 헤더를 지운다.
            // 남으면 이름을 바꾼 원본의 옛 헤더가 증분 빌드에서만 include된다(깨끗한 빌드와 결과가 갈린다). 변형과 무관한 한 벌이다.
            Remove(IspcTools.HeaderDirectory(request.OutputDirectory, module), produced, SearchOption.TopDirectoryOnly);
            // 묶음 디렉터리는 유니티를 켠 변형만 쓴다. 끈 빌드(검증 변형)가 켠 빌드의 묶음 파일을 지우지 않는다.
            if (request.Unity)
            {
                Remove(UnityBuild.DirectoryOf(request.OutputDirectory, module), batches, SearchOption.AllDirectories);
            }
        }

        // PCH를 켠 빌드는 이번 계획이 쓰지 않은 PCH 변형 디렉터리(<out>/Pch/<제공 모듈>/<변형>)를 지운다(8.4절 — 인자가 바뀌어 낡은
        // 변형이 수십–수백 MB씩 남지 않게). PCH를 끈 빌드는 지우지 않는다.
        if (request.Pch)
        {
            var used = plan.PchDirectories.ToHashSet(NativeToolchains.PathComparer);
            string pchRoot = Path.Combine(request.OutputDirectory, PchBuild.DirectoryName);
            foreach (string provider in PathProbe.IsDirectory(pchRoot) ? Directory.GetDirectories(pchRoot) : [])
            {
                foreach (string variant in Directory.GetDirectories(provider))
                {
                    if (used.Contains(variant))
                    {
                        continue;
                    }

                    try
                    {
                        Directory.Delete(variant, true);
                    }
                    catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                    {
                        Console.Error.WriteLine($"Build outputs: warning: cannot delete the stale PCH variant {variant}: {error.Message}");
                    }
                }
            }
        }

        static void Remove(string directory, HashSet<string> keep, SearchOption depth)
        {
            if (!PathProbe.IsDirectory(directory))
            {
                return;
            }

            foreach (string file in Directory.EnumerateFiles(directory, "*", depth).ToArray())
            {
                if (keep.Contains(file))
                {
                    continue;
                }

                try
                {
                    File.Delete(file);
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                {
                    Console.Error.WriteLine($"Build outputs: warning: cannot delete the stale file {file}: {error.Message}");
                }
            }
        }
    }

    private static async Task<FileStream> AcquireOutputLockAsync(string output, CancellationToken cancellationToken)
    {
        string path = Path.Combine(output, ".native-build.lock");
        while (true)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try
            {
                return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            }
            catch (IOException)
            {
                await Task.Delay(50, cancellationToken);
            }
        }
    }
}
