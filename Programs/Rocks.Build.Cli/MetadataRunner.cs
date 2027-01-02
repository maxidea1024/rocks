using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 모듈 소유 메타데이터를 생성한다(Docs/Design/ReflectionFoundations.ko.md 1.3–1.7절). 타깃에서 도달하는 메타데이터
/// 모듈을 의존 순서로 모듈마다 한 번 MetaCompiler로 실행하고, 모든 모듈의 inventory와 명세 집합을 검증한 뒤 생성
/// 헤더·생성 소스·descriptor를 한 번에 게시한다. 실행 중 산출물은 stage에 두며 의존 모듈은 stage의 descriptor와 생성
/// 루트를 본다(이전 빌드의 게시본을 보지 않는다). 생성 소스(&lt;stage&gt;/&lt;모듈&gt;/Source — 타입별 본문과 등록 함수 정의)는 include
/// 루트가 아니고 MetaCompiler가 컴파일하지 않는다 — 게시한 뒤 빌드가 그 모듈의 번역 단위로 컴파일한다. 그래서 여기의 게시 전 검증은
/// 생성 헤더까지다. verifySources를 켜면 MetaCompiler가 생성 소스도 게시 전에 컴파일해 본문 계약 위반을 원본 위치와 함께 알린다
/// (Docs/Design/ReflectionGeneratedSources.ko.md 6–7절).
/// </summary>
public static class MetadataRunner
{
    // 모듈 하나의 메타 생성(MetaCompiler·Clang) 제한이다. 성능 예산이 아니라 멈춘 도구를 끊는 장치이고, 큰 모듈(헤더 200개 안팎)을
    // 부하가 큰 기계에서 돌려도 넘지 않게 넉넉히 둔다(Docs/Design/ReflectionGeneratedSources.ko.md 6.3절).
    private static readonly TimeSpan MetaCompilerModuleTimeout = TimeSpan.FromMinutes(20);

    // ids 명령(identity 명세 읽기·쓰기) 하나의 제한이다. 뜻은 MetaCompilerModuleTimeout과 같다.
    private static readonly TimeSpan MetaIdsCommandTimeout = TimeSpan.FromMinutes(10);

    private static readonly StringComparer PathComparer =
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    /// <summary>
    /// roots는 native 빌드와 같은 root 모듈 집합이다(게임 빌드는 켠 플러그인 모듈을 더한다). null이면 타깃 모듈이다.
    /// 반환값은 0(성공 또는 메타데이터 모듈 없음) 또는 1(진단을 출력함)이다. jobs는 MetaCompiler 한 실행이 함께 돌리는 검증 컴파일
    /// 수다(빌드의 --jobs, null이면 MetaCompiler 기본값). verifySources는 게시 전에 생성 소스도 컴파일하게 한다
    /// (명령 옵션 --verify-metadata-sources on). session이 있으면 모듈마다 시간·자원을 보고에 남기고, 모드가 shadow면 메타 action 판정과 기록을
    /// 한다(Docs/Design/BuildReuse 2장 — shadow는 늘 생성한다).
    /// </summary>
    public static async Task<int> GenerateAsync(BuildContext context, NativeToolchain toolchain, MetadataPlan plan,
        TargetRules target, string compilerTool, CancellationToken cancellationToken, IReadOnlyList<string>? roots = null,
        int? jobs = null, bool verifySources = false, MetadataSession? session = null, bool verification = false,
        BuildPhases? phases = null)
    {
        // ActionGraph와 같이 모듈 이름은 대소문자를 무시해 비교한다.
        var byName = plan.Modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
        var reachable = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var order = new List<string>();
        var visiting = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        void Reach(string name)
        {
            if (!byName.TryGetValue(name, out NativeModuleInput? module))
            {
                throw new ArgumentException($"Target '{target.Name}': unknown module '{name}'.");
            }

            if (reachable.Contains(module.Name))
            {
                return;
            }

            if (!visiting.Add(module.Name))
            {
                throw new ArgumentException($"Target '{target.Name}': dependency cycle at '{module.Name}'.");
            }

            foreach (string dependency in module.AllDependencies)
            {
                Reach(dependency);
            }

            visiting.Remove(module.Name);
            reachable.Add(module.Name);
            order.Add(module.Name); // 후위 순서: 의존 모듈이 먼저다
        }

        foreach (string name in roots ?? target.Modules)
        {
            Reach(name);
        }

        // 실행 중 적재 모듈(DynamicModules)도 생성 대상이다. 링크 폐포를 다 본 뒤 따로 닿으므로 동적 관계는 순환 검사의 참조 사슬이 아니다
        // (Docs/Design/ModuleLoader 3.8절). 그 모듈의 descriptor import는 링크 의존만 따르므로 후위 순서가 그대로 생성 순서다.
        for (int index = 0; index < order.Count; ++index)
        {
            foreach (string dynamic in byName[order[index]].PluginModules.Concat(byName[order[index]].DynamicModules))
            {
                Reach(dynamic);
            }
        }

        var metadata = plan.Generated.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
        HashSet<string> entryModules = ModuleDefinitions.EntryModules(plan.Modules);
        List<MetadataModule> runs = order.Where(metadata.ContainsKey).Select(name => metadata[name]).ToList();
        List<NativeModuleInput> imported = order.Select(name => byName[name]).Where(module => module.ImportedMetadata is not null).ToList();
        // host가 정의하는 Sparks 선언 파일은 리플렉션이 없는 모듈에도 있으므로 생성할 모듈이 없어도 싣는다.
        // 설치 SDK의 켠 플러그인 모듈은 실행 파일이 참조하지 않아도(Editor 타깃) schema가 필요하다.
        HostBindingSchemas.Publish(context, order.Select(name => byName[name])
            .Concat(plan.Modules.Where(module => module.PrebuiltBindingSchemas.Count != 0)), plan.Generated.Select(module => module.Name));
        if (runs.Count == 0)
        {
            return 0;
        }

        string tag = Guid.NewGuid().ToString("N");
        string stage = Path.Combine(context.OutputDirectory, FileHashCache.MetadataStage, tag);
        string StageRoot(string module) => Path.Combine(stage, module);
        string StageDescriptor(string module) => Path.Combine(stage, module + MetadataModule.DescriptorSuffix);
        string StageBindingSchema(string module) => Path.Combine(stage, module + MetadataModule.BindingSchemaSuffix);
        string Inventory(string module) => Path.Combine(stage, module + ".inventory.json");

        // 생성 include 루트(자기 모듈 포함)를 이번 실행의 stage 루트로 바꾼다.
        var rootMap = new Dictionary<string, string>(PathComparer);
        // 생성 include 루트의 소유 모듈이다(모듈 DAG 간선 — Docs/Design/MetaCompilerSpeed.ko.md MCS0·MCS4).
        var rootOwner = new Dictionary<string, string>(PathComparer);
        foreach (MetadataModule run in runs)
        {
            rootMap[Path.GetFullPath(run.GeneratedPublic)] = Path.Combine(StageRoot(run.Name), "Public");
            rootMap[Path.GetFullPath(run.GeneratedPrivate)] = Path.Combine(StageRoot(run.Name), "Private");
            rootOwner[Path.GetFullPath(run.GeneratedPublic)] = run.Name;
            rootOwner[Path.GetFullPath(run.GeneratedPrivate)] = run.Name;
        }

        // 모듈마다 먼저 끝나야 하는 이번 실행의 모듈이다: --import로 받는 모듈과 --include-dir가 가리키는 생성 루트의 소유 모듈의 합집합.
        var predecessors = new Dictionary<string, IReadOnlyList<string>>(StringComparer.Ordinal);

        // 이번 실행에서 다시 만드는 출력의 (게시 경로, stage 경로) 쌍이다(Docs/Design/BuildReuse 2.4·2.5절). 모듈을 하나 돌 때마다 늘어나
        // 다음 모듈의 판정이 앞 모듈의 stage와 대조하게 한다.
        var stagePairs = new List<(string Published, string Staged)>();
        IEnumerable<(string Published, string Staged)> PairsOf(MetadataModule run) =>
        [
            (Path.GetFullPath(run.GeneratedPublic), Path.Combine(StageRoot(run.Name), "Public")),
            (Path.GetFullPath(run.GeneratedPrivate), Path.Combine(StageRoot(run.Name), "Private")),
            (Path.GetFullPath(run.GeneratedSource), Path.Combine(StageRoot(run.Name), MetadataModule.SourceDirectoryName)),
            (Path.GetFullPath(run.Descriptor), StageDescriptor(run.Name)),
            (Path.GetFullPath(run.BindingSchema), StageBindingSchema(run.Name)),
            (Path.GetFullPath(run.Inventory), Inventory(run.Name))
        ];
        // 게시 뒤 기록을 끝낼 모듈이다(의존 기록·key·형식 수 — 출력은 게시본으로 잰다).
        var recorded = new List<(MetadataModule Run, IReadOnlyList<StepKeyPart> Parts, MetadataActions.Dependencies Dependencies, int? Types, MetadataSharing? Sharing)>();
        var reports = new Dictionary<string, System.Text.Json.Nodes.JsonObject>(StringComparer.Ordinal);
        // on에서 hit라 건너뛴 모듈이다(게시본이 그대로 맞다 — ids verify·게시·기록을 하지 않는다, Docs/Design/BuildReuse 2.7절).
        var skipped = new HashSet<string>(StringComparer.Ordinal);
        // 건너뛴 모듈의 descriptor다(stage 경로 → 게시 경로). 뒤 모듈의 key가 게시본의 내용을 읽는다.
        var keptDescriptors = new System.Collections.Concurrent.ConcurrentDictionary<string, string>(PathComparer);
        // 건너뛴 모듈의 게시본을 stage로 옮기는 일이다. MetaCompiler를 돌릴 모듈이 처음 쓸 때 한 번만 돈다.
        var stageCopies = new Dictionary<string, Lazy<bool>>(StringComparer.Ordinal);
        HostTools.Require(compilerTool);
        string? toolId = session?.Records == true ? session.ToolId(compilerTool) : null;
        // 앞단 모드(Docs/Design/ReflectionHeaderParser.ko.md HP5 — ROCKS_META_FRONTEND). shadow는 clang 출력을 게시하고 새 앞단 출력과 대조한다.
        // 검증(test 명령)은 shadow가 기본이다(HPD15 — 로컬 검증 체인이 clang 검사를 유지한다).
        MetadataFrontEnd frontEnd = MetadataFrontEnds.FromEnvironment(verification ? MetadataFrontEnds.VerificationDefault : MetadataFrontEnds.Default);
        // 바뀐 모듈만 대조한다(HP5c). 나머지 모듈과 이 메타 단계의 공통 동작(저장소·병렬)은 새 앞단이다.
        HashSet<string>? compared = null;
        if (frontEnd == MetadataFrontEnd.Shadow && MetadataFrontEnds.ShadowSince(Environment.GetEnvironmentVariable(MetadataFrontEnds.Variable)) is string revision)
        {
            (string since, IReadOnlySet<string> changed) = await SourceWorkingSet.ChangedSinceAsync(context.RootDirectory, revision, toolchain.Environment, cancellationToken);
            IReadOnlyList<string> names = MetadataFrontEnds.ChangedModules(runs, changed);
            compared = new(names, StringComparer.Ordinal);
            frontEnd = MetadataFrontEnd.Header;
            Console.WriteLine($"  Rocks metadata: both front ends run for {names.Count} of {runs.Count} modules, the ones whose reflected headers or identity manifest changed since " +
                $"{since[..Math.Min(10, since.Length)]}{(names.Count == 0 ? "" : ": " + string.Join(", ", names))}");
            if (MetadataFrontEnds.Dependents(runs, names, name => byName[name].AllDependencies) is { Count: > 0 } dependents)
            {
                Console.WriteLine($"  Rocks metadata: {dependents.Count} unchanged modules depend on them directly and are not compared; if a reflected type changed its kind, name or module, " +
                    $"{MetadataFrontEnds.Variable}=shadow compares them all.");
            }

            string metaCompilerSources = Path.Combine(Path.GetFullPath(context.RootDirectory), "Programs", "Rocks.MetaCompiler");
            if (changed.Any(file => DirectoryPath.IsAtOrUnder(file, metaCompilerSources)))
            {
                Console.WriteLine($"  Rocks metadata: Rocks.MetaCompiler itself changed since then, so modules that did not change can differ too; {MetadataFrontEnds.Variable}=shadow compares them all.");
            }
        }

        bool Compares(MetadataModule run) => compared?.Contains(run.Name) ?? frontEnd == MetadataFrontEnd.Shadow;
        bool UsesHeader(MetadataModule run) => frontEnd == MetadataFrontEnd.Header && !Compares(run);
        // 이번 메타 단계가 리플렉션 뒤에 쓰는 출력 루트다(셰이더 파라미터). 리플렉션 판정은 그 아래를 입력 메모로 보지 않는다.
        string[] producedLater = [.. plan.ShaderParameters.Select(module => Path.GetFullPath(module.OutputRoot))];
        // 작업 사본끼리 결과를 나눠 쓴다(Docs/Design/BuildReuse 3.7절). clang 앞단은 key 밖의 헤더를 읽으므로 쓰지 않는다.
        MetadataResultStore? shared = frontEnd == MetadataFrontEnd.Header && string.IsNullOrEmpty(Environment.GetEnvironmentVariable(FrontEndDumpVariable)) ? session?.Shared : null;
        string? sharedToolId = shared is null ? null : session!.SharedToolId(compilerTool);
        var manifests = new List<(string Path, byte[] Snapshot)>();
        bool cleanupSafe = true;
        bool commandFailed = false;
        Exception? pendingError = null;
        // 빌드당 MetaCompiler 프로세스 하나(serve — Docs/Design/ReflectionHeaderParser.ko.md HP7c). 처음 쓸 때 띄운다(모두 건너뛰면 띄우지 않는다).
        MetaCompilerService? service = null;
        var serviceGate = new Lock();
        MetaCompilerService Service()
        {
            lock (serviceGate)
            {
                return service ??= MetaCompilerService.Start(compilerTool, context.RootDirectory, toolchain.Environment);
            }
        }

        try
        {
            foreach (MetadataModule run in runs)
            {
                manifests.Add((run.Manifest, BoundedFile.Read(run.Manifest, BoundedFile.MaximumIdentityBytes)));
            }

            // 1단계(순차): 모듈마다 인자·앞선 모듈을 정한다(정적 — 앞 모듈의 실행 결과에 기대지 않는다).
            var prepared = new List<(MetadataModule Run, List<string> Arguments, string PhaseReport, string DependencyRecord, string? DefinitionsPath)>();
            foreach (MetadataModule run in runs)
            {
                cancellationToken.ThrowIfCancellationRequested();
                NativeModuleInput owner = byName[run.Name];
                List<NativeModuleInput> dependencies = TransitiveDependencies(owner, byName);
                // import 범위는 보임이 아니라 도달(두 목록)이다. import한 descriptor의 타입(그 모듈의 private 타입 포함)이 쓰는 다른
                // 모듈 타입도 이어야 하므로 비공개 의존 쪽 descriptor까지 닫힌 집합이어야 한다(Docs/Design/BuildTargets 3.5절 BD8).
                NativeModuleInput[] importScope = LinkClosure.Of(owner.Name, byName, false).Select(name => byName[name]).ToArray();
                var arguments = new List<string> { compilerTool, "--module", run.Name };
                foreach (MetadataHeader header in run.Headers)
                {
                    arguments.AddRange(["--input", header.Path, "--include", header.Include]);
                    if (header.Private)
                    {
                        arguments.AddRange(["--private", header.Include]);
                    }
                }

                // 엔진 저장소 모듈(Core·Engine 아래, 시험 fixture 제외)이면 엔진 규칙(노출 필드 범주 필수 — EditorMetadata 1.6절)을 켠다.
                arguments.AddRange(["--module-kind", IsEngineModule(owner) ? "engine" : "other"]);
                arguments.AddRange(["--output-root", StageRoot(run.Name), "--descriptor", StageDescriptor(run.Name), "--binding-schema", StageBindingSchema(run.Name),
                    "--identity-manifest", run.Manifest, "--identity-inventory", Inventory(run.Name), "--compiler", toolchain.CompilerPath]);
                foreach (NativeModuleInput dependency in importScope)
                {
                    if (metadata.ContainsKey(dependency.Name))
                    {
                        arguments.AddRange(["--import", StageDescriptor(dependency.Name)]);
                    }
                    else if (dependency.ImportedMetadata is not null)
                    {
                        arguments.AddRange(["--import", dependency.ImportedMetadata.Descriptor]);
                    }
                }

                // native compile과 같은 순서/프로필을 사용한다. 다른 모듈의 private 설정을 누출하지 않는다.
                foreach (string argument in owner.AdditionalCompileArguments.Concat(NativeCompileProfile.ModuleArguments(toolchain, context.Configuration, owner,
                    NativeLanguage.Cpp, target.LinkType)))
                {
                    arguments.Add("--clang-arg=" + argument);
                }

                // 타깃 매크로 넷은 넘기지 않는다: 메타 컴파일러가 에디터·게임 두 조합을 스스로 정한다(Docs/Design/BuildTargets 3.4절 BS2c — 메타데이터는
                // 타깃과 무관한 합집합).

                // 모듈 정의는 native compile과 같은 정의 헤더로 넘긴다(Docs/Design/UnityBuildPch.ko.md 8.2절 — AST와 compile의 정의가
                // 갈라지지 않는다). 헤더는 여기서 쓰고, 빌드가 같은 내용을 다시 계산해 그대로 둔다.
                string[] defines = ModuleDefinitions.Of(owner, dependencies, entryModules.Contains(owner.Name), target.LinkType, toolchain.Platform);
                string? definitionsPath = null;
                if (defines.Length != 0)
                {
                    string definitions = ModuleDefinitions.PathOf(context.OutputDirectory, owner.Name);
                    definitionsPath = definitions;
                    AtomicFile.WriteIfChanged(definitions, new System.Text.UTF8Encoding(false).GetBytes(ModuleDefinitions.Content(defines)));
                    arguments.AddRange(["--definitions-header", definitions]);
                }

                var before = new SortedSet<string>(StringComparer.Ordinal);
                foreach (string directory in MetadataLayout.IncludeOrder(owner, byName))
                {
                    arguments.AddRange(["--include-dir", rootMap.TryGetValue(directory, out string? staged) ? staged : directory]);
                    if (rootOwner.TryGetValue(directory, out string? producer) && producer != run.Name)
                    {
                        before.Add(producer);
                    }
                }

                foreach (NativeModuleInput dependency in importScope)
                {
                    if (dependency.Name != run.Name && rootOwner.ContainsValue(dependency.Name))
                    {
                        before.Add(dependency.Name);
                    }
                }

                predecessors[run.Name] = [.. before];

                if (jobs is int verifyJobs)
                {
                    arguments.AddRange(["--jobs", verifyJobs.ToString(System.Globalization.CultureInfo.InvariantCulture)]);
                }

                if (verifySources)
                {
                    arguments.Add("--verify-sources");
                }

                // 리플렉션 클래스·struct의 표지(ROCKS_GENERATED_BODY)를 요구한다(Docs/Design/ReflectionGeneratedSources.ko.md 8.1절).
                arguments.Add("--require-generated-body");
                // inventory 대조는 생성 실행 안에서 한다(모듈마다 `ids verify` 프로세스를 띄우지 않는다 — ReflectionHeaderParser HP7c).
                arguments.Add("--verify-inventory");
                // 앞단(인자라 메타 key에 든다). shadow의 게시 출력은 clang 앞단 것이다.
                arguments.Add(UsesHeader(run) ? "--frontend=header" : "--frontend=clang");
                // clang-format은 빌드가 한 번 푼 실행 파일을 넘긴다(Docs/Design/BuildReuse 2.3절). 계측·의존 기록은 stage 바로 아래에 받는다.
                string phaseReport = Path.Combine(stage, run.Name + ".phase.json");
                string dependencyRecord = Path.Combine(stage, run.Name + ".meta.deps.json");
                if (session is not null)
                {
                    arguments.AddRange(["--phase-report", phaseReport]);
                    // 앞단 모델 덤프(Docs/Design/ReflectionHeaderParser.ko.md HP2 — 진단 자료, 인자라 메타 key에 든다).
                    if (Environment.GetEnvironmentVariable(FrontEndDumpVariable) is { Length: > 0 } dumpDirectory)
                    {
                        arguments.AddRange(["--frontend-dump", Path.GetFullPath(dumpDirectory)]);
                    }

                    if (session.Records)
                    {
                        arguments.AddRange(["--dependency-record", dependencyRecord]);
                    }
                }

                prepared.Add((run, arguments, phaseReport, dependencyRecord, definitionsPath));
            }

            phases?.Mark("metadata.prepare");
            // 2단계: 판정·실행·후처리는 앞선 모듈이 끝난 뒤 돈다(MetadataModuleScheduler — 새 앞단은 함께, clang·shadow는 하나씩). 공유 상태(stage 쌍·보고·
            // 건너뜀·기록)는 moduleGate로 묶고, 판정은 그 시점의 stage 쌍 사본으로 한다(앞선 모듈의 쌍은 이미 들어 있다).
            object moduleGate = new();
            List<(string Published, string Staged)> StagePairsSnapshot()
            {
                lock (moduleGate)
                {
                    return [.. stagePairs];
                }
            }

            // 건너뛴 모듈 run의 게시본을 stage로 옮긴다. 다 옮긴 뒤에 stage 쌍을 더하므로, 그 전의 판정은 게시본을 그대로 본다(내용은 같다).
            bool CopyToStage(MetadataModule run)
            {
                long copyStart = System.Diagnostics.Stopwatch.GetTimestamp();
                CopyPublishedToStage(run, StageRoot(run.Name), StageDescriptor(run.Name), StageBindingSchema(run.Name), Inventory(run.Name));
                TimeSpan copied = System.Diagnostics.Stopwatch.GetElapsedTime(copyStart);
                lock (moduleGate)
                {
                    stagePairs.AddRange(PairsOf(run));
                    reports[run.Name]["copyMilliseconds"] = (long)copied.TotalMilliseconds;
                }

                return true;
            }

            // MetaCompiler가 읽을 앞선 모듈의 stage를 채운다. 인자가 가리키는 다른 모듈의 stage 경로(--import·--include-dir)는 모두 앞선 모듈의 것이다.
            void StagePredecessors(string consumer)
            {
                foreach (string name in predecessors[consumer])
                {
                    Lazy<bool>? copy;
                    lock (moduleGate)
                    {
                        copy = stageCopies.GetValueOrDefault(name);
                    }

                    // 잠금 밖에서 옮긴다. 같은 모듈을 기다리는 다른 모듈은 Lazy가 끝날 때까지 기다린다.
                    _ = copy?.Value;
                }
            }

            async Task<int?> RunModuleAsync(MetadataModule run, List<string> arguments, string phaseReport, string dependencyRecord, string? definitionsPath)
            {
                cancellationToken.ThrowIfCancellationRequested();
                // 판정: 지난 기록이 지금도 맞는가. 앞서 다시 만든 모듈의 게시 경로는 그 stage와 대조하고(2.5절), 건너뛴 모듈은 게시본을 본다.
                // shadow는 늘 생성하고, on은 hit면 건너뛴다.
                string actionId = "meta:" + run.Name;
                StepJudgement? judgement = null;
                IReadOnlyList<StepKeyPart> keyParts = [];
                string? sharedKey = null;
                long judgeStart = System.Diagnostics.Stopwatch.GetTimestamp();
                if (session?.Store is StepRecordStore store)
                {
                    // shadow 기록은 clang 기록과 key가 다르다(clang 기록의 hit가 두 앞단 대조를 건너뛰지 않게).
                    List<string> keyArguments = [.. arguments.Skip(1)];
                    if (Compares(run))
                    {
                        keyArguments.Add("frontend-mode=shadow");
                    }

                    keyParts = ReflectionKey(session, run, keyArguments, stage, toolId!, definitionsPath, producedLater, UsesHeader(run),
                        keptDescriptors, UsesHeader(run) ? shared : null, sharedToolId, out sharedKey);
                    judgement = store.Judge(actionId, keyParts, session.Memo, MetadataActions.Redirect(StagePairsSnapshot(), producedLater));
                }

                TimeSpan judged = System.Diagnostics.Stopwatch.GetElapsedTime(judgeStart);
                // on이고 hit면 생성하지 않는다: 이 모듈의 "stage"는 게시본이다(2.7절 3항). 뒤 모듈의 인자는 여전히 stage를 가리키므로, 그 모듈을
                // 실제로 다시 만들 때 게시본을 stage로 옮긴다(StagePredecessors). 아무도 다시 만들지 않으면 옮기지 않는다.
                if (session is { Skips: true } && judgement is { Hit: true })
                {
                    keptDescriptors[Path.GetFullPath(StageDescriptor(run.Name))] = run.Descriptor;
                    lock (moduleGate)
                    {
                        stageCopies.Add(run.Name, new Lazy<bool>(() => CopyToStage(run)));
                        skipped.Add(run.Name);
                        reports[run.Name] = ModuleReport(run.Name, "reflection", TimeSpan.Zero, null, null, null, judgement);
                        reports[run.Name]["skipped"] = true;
                        reports[run.Name]["judgeMilliseconds"] = (long)judged.TotalMilliseconds;
                    }

                    session.NoteSkipped();
                    return null;
                }

                Directory.CreateDirectory(Path.Combine(StageRoot(run.Name), "Public"));
                Directory.CreateDirectory(Path.Combine(StageRoot(run.Name), "Private"));
                Directory.CreateDirectory(Path.Combine(StageRoot(run.Name), MetadataModule.SourceDirectoryName));
                // 인자는 응답 파일로 넘긴다: 헤더가 많은 모듈은 --input·--include 쌍만으로 Windows 명령줄 상한(32,767자)을 넘는다
                // (Docs/Design/ReflectionGeneratedSources.ko.md 6.3절). 파일은 한 줄에 인자 하나이고 모듈 출력 루트 밖(stage 바로
                // 아래)에 둔다 — 출력 루트 안이면 --check의 남는 파일 검사와 게시 대상에 섞인다.
                string response = MetadataActions.WriteResponseFile(Path.Combine(stage, run.Name + ".metacompiler.rsp"), arguments.Skip(1));
                long moduleStart = System.Diagnostics.Stopwatch.GetTimestamp();
                // 지역 기록이 맞지 않아도 다른 작업 사본이 같은 입력으로 만든 결과가 있으면 받는다. 그 뒤는 생성한 것과 같은 경로다.
                MetadataResult? received = null;
                if (sharedKey is not null && shared!.Restores)
                {
                    (string Published, string Staged)[] places = [.. PairsOf(run)];
                    received = shared.Restore(sharedKey, Path.Combine(stage, run.Name + ".shared"), path =>
                    {
                        foreach ((string published, string staged) in places)
                        {
                            if (DirectoryPath.IsAtOrUnder(path, published))
                            {
                                return PathComparer.Equals(path, published) ? staged : Path.Combine(staged, Path.GetRelativePath(published, path));
                            }
                        }

                        return null;
                    });
                    if (received is null)
                    {
                        // 받다 만 파일이 있으면 생성물과 섞인다.
                        foreach ((_, string staged) in places.Where(place => PathProbe.IsDirectory(place.Staged)))
                        {
                            Directory.Delete(staged, true);
                            Directory.CreateDirectory(staged);
                        }
                    }
                }

                // 받은 결과는 앞선 모듈의 stage를 읽지 않는다.
                if (received is null)
                {
                    StagePredecessors(run.Name);
                }

                ProcessResult generated = received is not null ? new ProcessResult(0, received.StdOut, received.StdErr)
                    : await Service().RunAsync([response], MetaCompilerModuleTimeout, cancellationToken);
                TimeSpan moduleElapsed = System.Diagnostics.Stopwatch.GetElapsedTime(moduleStart);
                Console.Write(generated.StdOut);
                Console.Error.Write(generated.StdErr);
                if (session is not null)
                {
                    System.Text.Json.Nodes.JsonObject moduleReport = ModuleReport(run.Name, "reflection", moduleElapsed, generated.Usage,
                        MetadataActions.ReadPhaseReport(phaseReport), MetadataActions.TypeCount(generated.StdOut, run.Name), judgement);
                    moduleReport["restored"] = received is not null;
                    moduleReport["judgeMilliseconds"] = (long)judged.TotalMilliseconds;
                    lock (moduleGate)
                    {
                        reports[run.Name] = moduleReport;
                    }
                }

                if (generated.ExitCode != 0)
                {
                    commandFailed = true;
                    return generated.ExitCode;
                }

                // 배치(MetadataLayout)가 모듈의 리플렉션 생성 소스로 넣은 파일을 MetaCompiler가 실제로 냈는지 확인한다. 이름 규칙이
                // 어긋난 도구 조합이면 여기서 멈춘다(게시 뒤 액션 그래프의 "Source does not exist"보다 원인이 분명하다).
                string stagedSources = Path.Combine(StageRoot(run.Name), MetadataModule.SourceDirectoryName);
                foreach (string relative in run.Headers.Select(MetadataModule.TypeSourceRelative).Append(MetadataModule.ModuleSourceName(run.Name)))
                {
                    if (!PathProbe.IsFile(Path.Combine(stagedSources, relative)))
                    {
                        throw new InvalidOperationException($"Module '{run.Name}': Rocks.MetaCompiler did not produce the generated source " +
                            $"'{relative.Replace('\\', '/')}'. Rebuild the host tools so that Rocks.Build.Cli and Rocks.MetaCompiler match.");
                    }
                }

                if (!PathProbe.IsFile(StageBindingSchema(run.Name)))
                {
                    throw new InvalidOperationException($"Module '{run.Name}': Rocks.MetaCompiler did not produce the Sparks binding schema. " +
                        "Rebuild the host tools so that Rocks.Build.Cli and Rocks.MetaCompiler match.");
                }

                // shadow: 같은 모듈을 새 앞단으로 한 번 더 돌려(clang 실행 없음) 출력을 byte 단위로 대조한다. 다르면 실패한다(HP5 완료 조건 — 차이 0).
                if (Compares(run))
                {
                    string shadowRoot = Path.Combine(stage, ".frontend-shadow", run.Name);
                    string shadowDescriptor = shadowRoot + MetadataModule.DescriptorSuffix;
                    string shadowBinding = shadowRoot + MetadataModule.BindingSchemaSuffix;
                    string shadowInventory = shadowRoot + ".inventory.json";
                    List<string> shadowArguments = MetadataFrontEnds.ShadowArguments(arguments, shadowRoot, shadowDescriptor, shadowBinding, shadowInventory);
                    string shadowResponse = MetadataActions.WriteResponseFile(Path.Combine(stage, run.Name + ".frontend-shadow.rsp"),
                        shadowArguments.Skip(1));
                    long shadowStart = System.Diagnostics.Stopwatch.GetTimestamp();
                    var shadowRun = await Service().RunAsync([shadowResponse], MetaCompilerModuleTimeout, cancellationToken);
                    lock (moduleGate)
                    {
                        if (reports.TryGetValue(run.Name, out System.Text.Json.Nodes.JsonObject? shadowEntry))
                        {
                            shadowEntry["headerFrontEndMilliseconds"] = (long)System.Diagnostics.Stopwatch.GetElapsedTime(shadowStart).TotalMilliseconds;
                        }
                    }

                    string? difference = shadowRun.ExitCode != 0
                        ? "the header front end failed:\n" + shadowRun.StdErr + shadowRun.StdOut
                        : MetadataFrontEnds.FirstDifference(
                            [(Path.Combine(StageRoot(run.Name), "Public"), Path.Combine(shadowRoot, "Public")),
                                (Path.Combine(StageRoot(run.Name), "Private"), Path.Combine(shadowRoot, "Private")),
                                (Path.Combine(StageRoot(run.Name), MetadataModule.SourceDirectoryName), Path.Combine(shadowRoot, MetadataModule.SourceDirectoryName))],
                            [(StageDescriptor(run.Name), shadowDescriptor), (StageBindingSchema(run.Name), shadowBinding), (Inventory(run.Name), shadowInventory)]);
                    if (difference is not null)
                    {
                        Console.Error.WriteLine($"error RMC3400: module {run.Name}: the header front end output differs from the clang front end: {difference}");
                        Console.Error.WriteLine("hint: Fix the header front end (Programs/Rocks.MetaCompiler/HeaderParsing) or the reflected header so both front ends agree " +
                            "(Docs/Design/ReflectionHeaderParser.ko.md HP5).");
                        commandFailed = true;
                        return 1;
                    }
                }

                lock (moduleGate)
                {
                    stagePairs.AddRange(PairsOf(run));
                }

                if (session is not null && session.Records)
                {
                    int? types = MetadataActions.TypeCount(generated.StdOut, run.Name);
                    MetadataActions.Dependencies read = received is not null
                        ? new([], [], [.. received.Probes.Select(path => new StepProbe(path, session.Memo.Exists(path)))], null, 0, 0)
                        : MetadataActions.ReadDependencies(session, dependencyRecord, stage, StagePairsSnapshot(), producedLater);
                    if (read.Problem is not null)
                    {
                        Console.WriteLine($"  Rocks metadata: module {run.Name}: not recorded ({read.Problem}).");
                    }
                    else
                    {
                        lock (moduleGate)
                        {
                            recorded.Add((run, keyParts, read, types, received is null ? SharingOf(sharedKey, run, read, generated) : null));
                        }
                    }

                    if (judgement is { Hit: true } && session.Store!.Get(actionId) is StepRecord previous &&
                        MetadataActions.CompareOutputs(previous, StagedOutputs(run, StageRoot(run.Name), StageDescriptor(run.Name),
                            StageBindingSchema(run.Name), Inventory(run.Name))) is string difference)
                    {
                        Console.WriteLine($"  Rocks metadata: module {run.Name}: shadow would-hit but output differs: {difference}");
                        session.NoteShadowMismatch();
                    }
                }

                return null;
            }

            // 새 앞단 모듈은 MetaCompiler 하나가 모듈당 100MB 남짓이라 함께 돌린다. clang·shadow는 모듈마다 거대한 AST JSON을 다루므로 지금처럼 하나씩 돈다.
            int moduleParallelism = frontEnd == MetadataFrontEnd.Header ? Math.Max(1, Math.Min(jobs ?? Environment.ProcessorCount, Environment.ProcessorCount)) : 1;
            using var clangGate = new SemaphoreSlim(1);
            int? moduleFailure = await MetadataModuleScheduler.RunAsync(prepared, item => item.Run.Name, predecessors, moduleParallelism,
                async item =>
                {
                    // 새 앞단과 섞여 돌 때도 clang 앞단은 하나씩이다.
                    bool clang = !UsesHeader(item.Run);
                    if (clang)
                    {
                        await clangGate.WaitAsync(cancellationToken);
                    }

                    try
                    {
                        return await RunModuleAsync(item.Run, item.Arguments, item.PhaseReport, item.DependencyRecord, item.DefinitionsPath);
                    }
                    finally
                    {
                        if (clang)
                        {
                            clangGate.Release();
                        }
                    }
                }, cancellationToken);
            if (moduleFailure is int moduleCode)
            {
                commandFailed = true;
                return moduleCode;
            }

            phases?.Mark("metadata.modules");
            // 명세별 inventory 검증은 생성 실행이 했다(--verify-inventory). 명세 사이 ID 중복 검증(SDK 동봉 명세 포함)만 여기서 한다.
            // 은퇴 항목만 남은 명세(ID 예약)도 넣어 예약된 ID·이름의 재사용을 막는다.
            var set = new List<string> { "ids", "verify-set" };
            foreach (string manifest in runs.Select(run => run.Manifest).Concat(plan.ReservedManifests)
                .Concat(imported.Select(module => module.ImportedMetadata!.IdentityManifest)))
            {
                set.AddRange(["--manifest", manifest]);
            }

            // 명세 집합 검사의 판정(shadow — 늘 돈다): key는 도구 ID와 모든 명세의 내용이다.
            IReadOnlyList<StepKeyPart> setParts = [];
            StepJudgement? setJudgement = null;
            if (session?.Store is StepRecordStore setStore)
            {
                setParts = [new("format", MetadataSession.KeyFormat), new("tool", toolId!),
                    new("manifests", MetadataActions.ContentsDigest(session, set.Where((_, index) => index > 1 && set[index - 1] == "--manifest"), null))];
                setJudgement = setStore.Judge("meta-ids-set", setParts, session.Memo);
            }

            long setStart = System.Diagnostics.Stopwatch.GetTimestamp();
            // on이고 명세 집합이 그대로면(hit) 집합 검사를 건너뛴다(key가 도구와 모든 명세의 내용이다).
            bool setSkipped = session is { Skips: true } && setJudgement is { Hit: true };
            int unique = 0;
            if (!setSkipped)
            {
                ProcessResult setResult = await Service().RunAsync(set, MetaIdsCommandTimeout, cancellationToken);
                Console.Write(setResult.StdOut);
                Console.Error.Write(setResult.StdErr);
                unique = setResult.ExitCode;
            }

            if (setSkipped)
            {
                session!.NoteSkipped();
            }

            if (session is not null)
            {
                session.Report(new()
                {
                    ["action"] = "meta-ids-set",
                    ["kind"] = "ids-set",
                    ["milliseconds"] = (long)System.Diagnostics.Stopwatch.GetElapsedTime(setStart).TotalMilliseconds,
                    ["decision"] = Decision(setJudgement),
                    ["skipped"] = setSkipped
                });
            }

            if (unique != 0)
            {
                commandFailed = true;
                return unique;
            }

            phases?.Mark("metadata.identities");
            // 백업은 생성 include 디렉터리 밖에 둔다(복구에 실패해 남은 백업이 다음 게시의 잉여 파일로 지워지지 않게).
            long publishStart = System.Diagnostics.Stopwatch.GetTimestamp();
            // 다시 생성한 모듈만 게시한다(건너뛴 모듈의 게시본은 그대로다 — 2.7절 6항).
            MetadataOutputTransaction.Publish(PublishItems([.. runs.Where(run => !skipped.Contains(run.Name))], StageRoot, StageDescriptor,
                StageBindingSchema, Inventory), manifests, cancellationToken,
                backupDirectory: Path.Combine(context.OutputDirectory, ".metadata-backup", tag));
            if (session is not null)
            {
                foreach (MetadataModule run in runs)
                {
                    session.Report(reports[run.Name]);
                }

                // 모듈 DAG 임계 경로(모듈 벽시계 시간 가중 — 건너뛴 모듈은 0)다. 병렬(MCS4)의 하한이다.
                session.NoteCriticalPath(MetadataActions.CriticalPath([.. runs.Select(run => run.Name)], predecessors,
                    name => reports[name]["milliseconds"]?.GetValue<long>() ?? 0));

                session.Report(new()
                {
                    ["action"] = "meta-publish",
                    ["kind"] = "publish",
                    ["milliseconds"] = (long)System.Diagnostics.Stopwatch.GetElapsedTime(publishStart).TotalMilliseconds
                });
                // 기록은 게시본으로 끝낸다: 출력의 (크기, 시각, 파일 ID)는 게시한 파일의 것이다(2.5절 출력 검증).
                // 모듈마다의 출력은 나란히 재고 기록은 모듈 순서로 남긴다.
                var measured = new Dictionary<string, StepOutput>[recorded.Count];
                string[][] directories = [.. recorded.Select(item => new[] { item.Run.GeneratedPublic, item.Run.GeneratedPrivate, item.Run.GeneratedSource })];
                ParallelReads.For(recorded.Count, index =>
                {
                    MetadataModule run = recorded[index].Run;
                    measured[index] = MetadataActions.MeasureOutputs([run.Descriptor, run.BindingSchema, run.Inventory], directories[index]);
                });
                for (int index = 0; index < recorded.Count; ++index)
                {
                    (MetadataModule run, IReadOnlyList<StepKeyPart> parts, MetadataActions.Dependencies dependencies, int? types, MetadataSharing? sharing) = recorded[index];
                    session.Pend("meta:" + run.Name, new StepRecord(StepRecordStore.KeyOf(parts), parts, measured[index],
                        [.. directories[index].Select(Path.GetFullPath)], dependencies.Files, dependencies.Enumerations, dependencies.Probes, types), sharing);
                }

                if (session.Records && !setSkipped)
                {
                    session.Pend("meta-ids-set", new StepRecord(StepRecordStore.KeyOf(setParts), setParts, new Dictionary<string, StepOutput>(), [], [], [], []));
                }
            }

            phases?.Mark("metadata.publish");
            return 0;
        }
        catch (Exception error)
        {
            pendingError = error;
            // 아직 실행 중일 수 있는 child가 사용한 임시 파일은 삭제하지 않는다.
            if (error is ProcessCleanupException)
            {
                cleanupSafe = false;
            }

            throw;
        }
        finally
        {
            // 서버가 남은 요청을 마친 뒤에 stage를 지운다(요청이 stage의 응답 파일·출력을 쓴다).
            if (service is not null)
            {
                await service.DisposeAsync();
            }

            if (cleanupSafe)
            {
                MetadataTemporaryCleanup.Finish([stage], pendingError is not null || commandFailed,
                    delete: path =>
                    {
                        if (PathProbe.IsDirectory(path))
                        {
                            // 파일이 수천 개라 나란히 지우고 남은 폴더를 지운다.
                            string[] staged = Directory.GetFiles(path, "*", SearchOption.AllDirectories);
                            ParallelReads.For(staged.Length, index => File.Delete(staged[index]));
                            Directory.Delete(path, true);
                        }
                    });
            }
        }
    }

    // 나눠 쓸 수 있는 실행이면 넣을 것을 돌려준다: key가 담지 않은 파일을 읽거나 폴더를 열거하지 않았고, 존재를 확인한 것은 있는 자기 헤더뿐이다. 그래야 같은
    // key가 같은 결과를 뜻한다(Docs/Design/BuildReuse 3.7절).
    private static MetadataSharing? SharingOf(string? key, MetadataModule run, MetadataActions.Dependencies read, ProcessResult generated)
    {
        var headers = run.Headers.Select(header => Path.GetFullPath(header.Path)).ToHashSet(PathComparer);
        return key is null || read.Files.Count != 0 || read.Enumerations.Count != 0 || !read.Probes.All(probe => probe.Exists && headers.Contains(Path.GetFullPath(probe.Path)))
            ? null : new(key, new(generated.StdOut, generated.StdErr, [.. read.Probes.Select(probe => probe.Path)]));
    }

    // 메타 action key(Docs/Design/BuildReuse 2.3절)다. arguments는 응답 파일의 인자(도구 경로 제외)다.
    // produced는 이번 메타 단계가 나중에 쓰는 출력 루트다 — 그 이름 목록은 단계 안에서 바뀌므로 key에 넣지 않는다(그 아래 연 파일은 의존 기록이
    // 직접 해시한다).
    // 모듈 폴더(저장소 루트 기준)가 Core/·Engine/ 아래이고 시험 전용 모듈(TestOnly — Docs/Design/BuildTargets 3.3절 BD62)이 아닌지다.
    internal static bool IsEngineModule(NativeModuleInput module)
    {
        string directory = (module.ModuleDirectory ?? "").Replace('\\', '/').TrimStart('/');
        return (directory.StartsWith("Core/", StringComparison.Ordinal) || directory.StartsWith("Engine/", StringComparison.Ordinal)) &&
            !module.TestOnly;
    }

    private static IReadOnlyList<StepKeyPart> ReflectionKey(MetadataSession session, MetadataModule run, IReadOnlyList<string> arguments, string stage,
        string toolId, string? definitions, IReadOnlyList<string> produced, bool headerFrontEnd, IReadOnlyDictionary<string, string> kept,
        MetadataResultStore? shared, string? sharedToolId, out string? sharedKey)
    {
        // include 디렉터리 목록은 clang이 헤더를 찾는 문맥이다. 새 앞단은 모듈 리플렉션 헤더와 import descriptor만 읽으므로(Docs/Design/ReflectionHeaderParser.ko.md
        // 8절) 목록을 key에 넣지 않는다 — 의존 모듈 include 폴더에 파일이 생기거나 지워져도 메타를 다시 돌리지 않는다.
        var listings = new List<string>();
        for (int index = 0; !headerFrontEnd && index + 1 < arguments.Count; ++index)
        {
            if (arguments[index] == "--include-dir" && !DirectoryPath.IsAtOrUnder(arguments[index + 1], stage) && PathProbe.IsDirectory(arguments[index + 1]) &&
                !produced.Any(root => DirectoryPath.IsAtOrUnder(arguments[index + 1], root)))
            {
                listings.Add(arguments[index + 1]);
                listings.Add(session.Memo.Listing(arguments[index + 1], session.Root, session.OutputDirectory));
            }
        }

        IEnumerable<string> imports = arguments.Where((_, index) => index > 0 && arguments[index - 1] == "--import");
        List<string> keyed = MetadataActions.KeyedArguments(arguments, stage);
        string[] outputs = [run.GeneratedPublic, run.GeneratedPrivate, run.GeneratedSource, run.Descriptor, run.BindingSchema, run.Inventory];
        List<string> inputContents = MetadataActions.Contents(session, run.Headers.Select(header => header.Path), null);
        List<string> definitionContents = definitions is null ? ["none"] : MetadataActions.Contents(session, [definitions], null);
        List<string> manifestContents = MetadataActions.Contents(session, [run.Manifest], null);
        List<string> importContents = MetadataActions.Contents(session, imports, stage, kept);
        // 지역 key와 같은 값을 작업 사본의 자리를 뺀 철자로 담는다. 구획 이름이 목록의 경계를 가른다.
        sharedKey = shared is null ? null : MetadataResultStore.KeyOf(new[]
        {
            [MetadataSession.KeyFormat, sharedToolId!, session.ToolchainKey], ["arguments", .. keyed], ["outputs", .. outputs], ["inputs", .. inputContents],
            ["definitions", .. definitionContents], ["manifest", .. manifestContents], new List<string> { "imports" }, importContents
        }.SelectMany(part => part).Select(shared.Normalize));
        return
        [
            new("format", MetadataSession.KeyFormat),
            new("tool", toolId),
            new("toolchain", session.ToolchainKey),
            new("arguments", ToolchainIdentity.Digest(keyed)),
            new("outputs", ToolchainIdentity.Digest(outputs)),
            new("inputs", ToolchainIdentity.Digest(inputContents)),
            new("definitions", definitions is null ? "none" : ToolchainIdentity.Digest(definitionContents)),
            new("manifest", ToolchainIdentity.Digest(manifestContents)),
            new("imports", ToolchainIdentity.Digest(importContents)),
            new("listings", ToolchainIdentity.Digest(listings))
        ];
    }

    // 모듈 하나의 보고 항목이다(Docs/Design/BuildReuse 2.8절).
    /// <summary>
    /// 앞단 모델 덤프 디렉터리를 정하는 환경 변수다(Docs/Design/ReflectionHeaderParser.ko.md HP2). 있으면 MetaCompiler에 <c>--frontend-dump</c>로 넘긴다.
    /// 진단용이고 HP5에서 shadow 비교 옵션으로 바뀐다.
    /// </summary>
    public const string FrontEndDumpVariable = "ROCKS_META_FRONTEND_DUMP";

    private static System.Text.Json.Nodes.JsonObject ModuleReport(string module, string kind, TimeSpan elapsed, ProcessUsage? usage,
        System.Text.Json.Nodes.JsonNode? phases, int? count, StepJudgement? judgement) => new()
        {
            ["action"] = (kind == "reflection" ? "meta:" : "shader-parameters:") + module,
            ["kind"] = kind,
            ["milliseconds"] = (long)elapsed.TotalMilliseconds,
            ["cpuMilliseconds"] = usage is null ? null : (long)usage.CpuTime.TotalMilliseconds,
            ["peakWorkingSetBytes"] = usage?.PeakWorkingSetBytes,
            ["count"] = count,
            ["metaCompiler"] = phases,
            ["decision"] = Decision(judgement)
        };

    internal static System.Text.Json.Nodes.JsonObject? Decision(StepJudgement? judgement) => judgement is null ? null : new()
    {
        ["wouldHit"] = judgement.Hit,
        ["reason"] = judgement.Hit ? null : judgement.Reason
    };

    // on에서 건너뛴 모듈의 게시본을 stage로 옮긴다(생성 Public·Private·Source 파일, descriptor, binding schema, inventory). 뒤 모듈의 MetaCompiler가
    // shadow와 같은 stage 경로에서 읽게 한다(Docs/Design/BuildReuse 2.7절 9항).
    private static void CopyPublishedToStage(MetadataModule run, string stageRoot, string descriptor, string bindingSchema, string inventory)
    {
        foreach ((string folder, string published) in new[] { ("Public", run.GeneratedPublic), ("Private", run.GeneratedPrivate),
                     (MetadataModule.SourceDirectoryName, run.GeneratedSource) })
        {
            string target = Path.Combine(stageRoot, folder);
            Directory.CreateDirectory(target);
            if (!PathProbe.IsDirectory(published))
            {
                continue;
            }

            foreach (string file in Directory.EnumerateFiles(published, "*", SearchOption.AllDirectories))
            {
                string destination = Path.Combine(target, Path.GetRelativePath(published, file));
                Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
                File.Copy(file, destination, true);
            }
        }

        foreach ((string published, string staged) in new[] { (run.Descriptor, descriptor), (run.BindingSchema, bindingSchema), (run.Inventory, inventory) })
        {
            Directory.CreateDirectory(Path.GetDirectoryName(staged)!);
            File.Copy(published, staged, true);
        }
    }

    // 모듈의 이번 생성물이다(게시 경로 → stage 파일). shadow 대조에 쓴다.
    private static Dictionary<string, string> StagedOutputs(MetadataModule run, string stageRoot, string descriptor, string bindingSchema, string inventory)
    {
        var staged = new Dictionary<string, string>(PathComparer);
        foreach ((string folder, string published) in new[] { ("Public", run.GeneratedPublic), ("Private", run.GeneratedPrivate),
                     (MetadataModule.SourceDirectoryName, run.GeneratedSource) })
        {
            string source = Path.Combine(stageRoot, folder);
            foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
            {
                staged[Path.GetFullPath(Path.Combine(published, Path.GetRelativePath(source, file)))] = file;
            }
        }

        staged[Path.GetFullPath(run.Descriptor)] = descriptor;
        staged[Path.GetFullPath(run.BindingSchema)] = bindingSchema;
        staged[Path.GetFullPath(run.Inventory)] = inventory;
        return staged;
    }

    // stage의 생성물을 게시 위치로, 게시 위치에만 있는 잉여 생성 파일은 삭제 항목으로 만든다. 대소문자만 다른 경로는
    // 그 볼륨이 대소문자를 무시할 때만 삭제하지 않는다 — 같은 파일이라 쓰기 항목이 이미 덮어쓴다(macOS 기본·Windows).
    // 대소문자를 구분하는 볼륨에서는 다른 파일이므로 지운다.
    private static List<(string? Staged, string Final)> PublishItems(IReadOnlyList<MetadataModule> runs,
        Func<string, string> stageRoot, Func<string, string> stageDescriptor, Func<string, string> stageBindingSchema, Func<string, string> stageInventory)
    {
        var items = new List<(string? Staged, string Final)>();
        foreach (MetadataModule run in runs)
        {
            foreach ((string staged, string published) in new[] { ("Public", run.GeneratedPublic), ("Private", run.GeneratedPrivate),
                         (MetadataModule.SourceDirectoryName, run.GeneratedSource) })
            {
                string source = Path.Combine(stageRoot(run.Name), staged);
                var produced = new HashSet<string>(StringComparer.Ordinal);
                var producedIgnoringCase = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
                {
                    string final = Path.Combine(published, Path.GetRelativePath(source, file));
                    produced.Add(Path.GetFullPath(final));
                    producedIgnoringCase.Add(Path.GetFullPath(final));
                    items.Add((file, final));
                }

                if (PathProbe.IsDirectory(published))
                {
                    foreach (string existing in Directory.EnumerateFiles(published, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
                    {
                        string full = Path.GetFullPath(existing);
                        bool sameFile = produced.Contains(full) || (producedIgnoringCase.Contains(full) && CaseInsensitiveVolume(full));
                        if (!sameFile)
                        {
                            items.Add((null, existing));
                        }
                    }
                }
            }

            items.Add((stageDescriptor(run.Name), run.Descriptor));
            items.Add((stageBindingSchema(run.Name), run.BindingSchema));
            // identity inventory도 게시한다(Docs/Design/BuildReuse 2.2절 — 메타 action의 출력이고 ids verify 판정의 입력이다).
            items.Add((stageInventory(run.Name), run.Inventory));
        }

        return items;
    }

    // 있는 파일의 이름 대소문자를 바꾼 경로가 같은 파일로 열리면 그 볼륨은 대소문자를 무시한다. 바꿀 글자가 없으면
    // 구분하는 것으로 본다(지우는 쪽이 안전하지 않으므로 아무 이름도 같은 파일로 보지 않는다).
    private static bool CaseInsensitiveVolume(string existing)
    {
        string name = Path.GetFileName(existing);
        string swapped = new(name.Select(c => char.IsUpper(c) ? char.ToLowerInvariant(c) : char.ToUpperInvariant(c)).ToArray());
        return !string.Equals(name, swapped, StringComparison.Ordinal) && PathProbe.IsFile(Path.Combine(Path.GetDirectoryName(existing)!, swapped));
    }

    // module의 컴파일 환경에 보이는 의존 모듈이다(전파 정의 — ModuleVisibility, Docs/Design/BuildTargets 3.5절 BD8).
    private static List<NativeModuleInput> TransitiveDependencies(NativeModuleInput module, IReadOnlyDictionary<string, NativeModuleInput> byName) =>
        ModuleVisibility.Of(module, byName, (name, from) =>
            throw new ArgumentException($"Module '{from}' depends on unknown module '{name}'."));
}
