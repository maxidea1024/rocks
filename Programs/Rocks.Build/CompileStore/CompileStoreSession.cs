using System.Collections.Concurrent;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 빌드 하나가 공유 저장소를 쓰는 창구다(Docs/Design/BuildReuse 3.5절). 지역 기록으로 다시 쓸 수 없는 컴파일마다 <see cref="Find"/>로 같은 입력의
/// 결과를 찾고, 새로 컴파일한 것은 <see cref="Add"/>로 모아 두었다가 빌드가 끝나 입력이 바뀌지 않았음을 확인한 뒤 <see cref="Publish"/>로 넣는다.
/// 저장소의 어떤 실패도 빌드를 실패시키거나 기다리게 하지 않는다.
/// </summary>
internal sealed class CompileStoreSession
{
    // 항목의 뜻을 바꾸면 올린다. 전의 항목은 찾아지지 않는다.
    private const string KeyFormat = "rocks-compile-store-key 1";

    // 모듈이 늘어도 다시 쓰는 판정의 key다(Docs/Design/BuildReuse 11.6절).
    private const string ModuleKeyFormat = "rocks-compile-store-key 1 module-reuse 1";

    // 이만큼 잇따라 실패하면 이 빌드에서는 더 쓰지 않는다(빠진 드라이브, 가득 찬 디스크).
    internal const int MaximumErrorsInRow = 32;

    private const int MaximumPublishThreads = 8;

    private readonly CompileStoreSettings settings;

    private readonly SharedCompileStore store;

    private readonly NativeBuildRequest request;

    private readonly string toolchainKey;

    private readonly byte[][] rootSpellings;

    private readonly BuildInputs inputs;

    private readonly IncludeCheck includes;

    private readonly WorkspacePaths workspace;

    private readonly string generatedInfo;

    private readonly Dictionary<string, NativeAction> producers;

    private readonly ConcurrentDictionary<string, Lazy<PchContext?>> pchs = new(StringComparer.Ordinal);

    private readonly ConcurrentQueue<Pending> pending = new();

    private int errorsInRow;

    // PCH 하나의 정체다: 1차 key에 드는 값과, PCH가 연 파일.
    private sealed record PchContext(string Digest, IReadOnlyList<DependencyEntry> Dependencies);

    private sealed record Pending(NativeAction Action, IReadOnlyList<string> Keys, IncludeState Includes, string StdOut, string StdErr);

    /// <summary>찾은 결과다. 경로는 이 작업 사본의 것이다.</summary>
    /// <param name="Dependencies">PCH가 연 파일까지 모두 든 의존 목록.</param>
    /// <param name="ByModules">모듈이 늘어도 다시 쓰는 판정으로만 찾은 것인가다.</param>
    public sealed record Found(StoreEntry Entry, string Path, IReadOnlyList<DependencyEntry> Dependencies, IncludeState Includes, bool ByModules);

    private CompileStoreSession(CompileStoreSettings settings, NativeBuildRequest request, NativePlan plan, string toolchainKey, BuildInputs inputs,
        IncludeCheck includes, CompileStoreHooks? hooks)
    {
        this.settings = settings;
        this.request = request;
        this.toolchainKey = toolchainKey;
        rootSpellings = Spellings(DirectoryPath.Full(request.RootDirectory));
        this.inputs = inputs;
        this.includes = includes;
        store = new(settings, hooks);
        workspace = new(request.RootDirectory, DirectoryPath.Full(request.OutputDirectory, request.RootDirectory));
        generatedInfo = Path.Combine(workspace.Output, "BuildInfo");
        producers = plan.Actions.SelectMany(action => action.Outputs.Select(output => (output, action)))
            .ToDictionary(pair => pair.output, pair => pair.action, NativeToolchains.PathComparer);
    }

    /// <summary>이 빌드의 결과다.</summary>
    public CompileStoreReport Report { get; } = new();

    public CompileStoreMode Mode => settings.Mode;

    private bool Writes => settings.Mode is CompileStoreMode.On or CompileStoreMode.Verify;

    /// <summary>
    /// 이 빌드가 쓸 창구다. 끈 빌드, object가 작업 사본의 자리에 기대는 구성, 정밀 include 검증을 켜지 않은 빌드, 시간을 재는 빌드(<c>--timing</c>, unity-profile)는 null이다.
    /// </summary>
    public static CompileStoreSession? Start(NativeBuildRequest request, NativePlan plan, string toolchainKey, BuildInputs inputs, CompileStoreHooks? hooks = null)
    {
        if (request.CompileStore is not { Mode: not CompileStoreMode.Off } settings || request.Timing || request.MeasureProcesses ||
            inputs.Includes is not { Mode: NativeIncludeCheck.On } includes ||
            !ActionGraph.MakesWorkspaceIndependentObjects(request.Toolchain.Platform, request.Configuration))
        {
            return null;
        }

        return new(settings, request, plan, toolchainKey, inputs, includes, hooks);
    }

    /// <summary>저장소에 두는 액션인가다: 생성 빌드 정보를 뺀 컴파일.</summary>
    public bool Covers(NativeAction action) => action.Kind == "Compile" && IncludeCheck.Applies(action) && action.Source is string source &&
        !Fingerprints.IsUnder(DirectoryPath.Full(source), generatedInfo);

    /// <summary>같은 입력으로 만든 결과를 찾는다. 없으면 null이다.</summary>
    public Found? Find(NativeAction action)
    {
        if (!Covers(action) || Stopped)
        {
            return null;
        }

        return Attempt<Found?>(() =>
        {
            CompileStoreMiss miss = CompileStoreMiss.Absent;
            foreach (bool byModules in Formats(action, settings.Mode == CompileStoreMode.Verify))
            {
                if (KeyOf(action, byModules, out PchContext? pch) is not string key)
                {
                    return null;
                }

                if (Match(action, key, byModules, pch, ref miss) is Found found)
                {
                    return found;
                }
            }

            Report.Miss(miss);
            return null;
        }, null);
    }

    // 쓰는 key의 형식이다. 참은 모듈이 늘어도 다시 쓰는 판정의 것이다. 그 판정을 켜기 전에는 견줄 때만 그것으로 찾는다 — 확인하지 않은 판정의 object를 주지 않는다.
    // 넣을 때는 둘 다 쓴다. 다음에 견줄 빌드가 찾을 수 있게 한다.
    private bool[] Formats(NativeAction action, bool both) => includes.Modules is not ModuleCheck modules || !modules.Covers(action) ? [false]
        : modules.Mode == NativeModuleReuse.On ? [true] : both ? [false, true] : [false];

    private Found? Match(NativeAction action, string key, bool byModules, PchContext? pch, ref CompileStoreMiss miss)
    {
        foreach ((string path, StoreEntry entry) in store.Candidates(key, Report.Damage))
        {
            DependencyEntry[] own = [.. entry.Dependencies.Select(dependency => dependency with { Path = workspace.Localize(dependency.Path) })];
            if (byModules)
            {
                // 정의 헤더의 내용은 key와 매크로의 값이 본다. 의존 기록에는 이 작업 사본의 것을 적는다.
                own = [.. own.Select(dependency => ModuleCheck.IsDefinitions(action, dependency.Path) ? dependency with { Hash = inputs.Content(dependency.Path) } : dependency)];
            }

            if (!own.All(Current))
            {
                miss = miss == CompileStoreMiss.Include ? miss : CompileStoreMiss.Dependency;
                continue;
            }

            DependencyEntry[] dependencies = entry.WithPch ? [.. own, .. pch?.Dependencies ?? []] : own;
            IncludeState state = Map(entry.Includes, workspace.Localize);
            if (includes.Difference(action, dependencies, state) is not null || (byModules && includes.ModuleDifference(action, dependencies, state) is not null))
            {
                miss = CompileStoreMiss.Include;
                continue;
            }

            return new(entry, path, dependencies, state, byModules);
        }

        return null;
    }

    /// <summary>
    /// 찾은 결과의 출력과 의존 기록을 <paramref name="staged"/>(<see cref="NativeAction.Outputs"/>의 순서)에 만든다. 하나라도 없거나 깨졌으면 거짓이고
    /// 만들던 파일을 지운다.
    /// </summary>
    public bool TryStage(NativeAction action, Found found, IReadOnlyList<string> staged)
    {
        bool complete = Attempt(() =>
        {
            int record = IndexOf(action, action.DependencyRecord!);
            if (!found.Entry.Outputs.Select(output => output.Index).Append(record).Order().SequenceEqual(Enumerable.Range(0, staged.Count)))
            {
                SharedCompileStore.Remove(found.Path);
                Report.Damage();
                return false;
            }

            foreach (StoredOutput output in found.Entry.Outputs)
            {
                if (!store.TryCopy(output, staged[output.Index]))
                {
                    // 출력이 지워졌거나 깨진 항목은 쓸모가 없다.
                    SharedCompileStore.Remove(found.Path);
                    return false;
                }
            }

            File.WriteAllBytes(staged[record], DependencyRecord.Encode(found.Dependencies));
            store.Touch(found.Path);
            return true;
        }, false);
        if (complete)
        {
            Report.Restore(action.Id, found.Entry.Outputs.Sum(output => output.Size));
            return true;
        }

        Report.Miss(CompileStoreMiss.Absent);
        foreach (string path in staged)
        {
            // 지우지 못해도 컴파일러가 같은 자리에 다시 쓴다.
            SharedCompileStore.Remove(path);
        }

        return false;
    }

    /// <summary>컴파일러의 글을 이 작업 사본의 경로로 되돌린다.</summary>
    public string Text(string stored) => workspace.Localize(stored);

    /// <summary>방금 컴파일해 게시한 액션을 넣을 목록에 더한다. 실제로 넣는 것은 <see cref="Publish"/>다.</summary>
    public void Add(NativeAction action, IncludeState state, string stdout, string stderr)
    {
        if (!Writes || Stopped || !Covers(action) || state.Names == IncludeState.Unknown || !workspace.RoundTrips(stdout) || !workspace.RoundTrips(stderr))
        {
            return;
        }

        string[] keys = Attempt<string[]>(() => [.. Formats(action, true).Where(byModules => !byModules || state.Modules is not null)
            .Select(byModules => KeyOf(action, byModules, out _)).OfType<string>()], []);
        if (keys.Length != 0)
        {
            pending.Enqueue(new(action, keys, state, stdout, stderr));
        }
    }

    /// <summary><see cref="CompileStoreMode.Verify"/>: 방금 컴파일한 출력이 저장소의 것과 같은지 본다.</summary>
    public void Compare(NativeAction action, Found found)
    {
        foreach (StoredOutput output in found.Entry.Outputs)
        {
            string actual = inputs.Content(action.Outputs[output.Index]);
            if (actual != output.Hash)
            {
                Report.Differ(action.Id, $"{Path.GetFileName(action.Outputs[output.Index])} is {actual[..12]} here and {output.Hash[..12]} in the store");
                return;
            }
        }

        Report.Same(found.ByModules);
    }

    /// <summary>
    /// <see cref="CompileStoreMode.Verify"/>: 저장소에 결과가 있는 액션인데 컴파일이 실패했다. 켠 빌드였다면 낡은 출력을 받았을 것이므로 다르다고 센다.
    /// </summary>
    public void Fail(NativeAction action, string reason) => Report.Differ(action.Id, reason + ", but the store has a result for it");

    /// <summary>
    /// 모아 둔 것을 넣고 저장소를 조금 비운다. 빌드가 끝나고 입력이 시작할 때와 같음을 확인한 뒤에만 부른다 — 도는 중에 바뀐 입력으로 만든 출력은 어느
    /// 입력의 것인지 알 수 없다.
    /// </summary>
    public void Publish()
    {
        if (!Writes)
        {
            return;
        }

        Parallel.ForEach(pending, new ParallelOptions { MaxDegreeOfParallelism = Math.Clamp(request.MaxParallelism, 1, MaximumPublishThreads) }, item =>
        {
            if (!Stopped && Attempt(() => PublishOne(item), false, publishing: true))
            {
                Report.Publish();
            }
        });
        if (!Stopped)
        {
            Attempt(() => new StoreCollector(store.Layout, settings).Run(store.Added), null, publishing: true);
        }
    }

    /// <summary>
    /// 도는 중의 알림에 지금까지의 수를 한 줄 덧붙인다(<see cref="CompileStoreMode.Verify"/>에서만). 강제로 꺼진 빌드에도 그때까지 견준 수가 로그에 남는다.
    /// </summary>
    public Action<string> WithProgress(Action<string> write) => settings.Mode != CompileStoreMode.Verify ? write : line =>
    {
        write(line);
        write("So far: " + Report.Summary(settings.Mode));
    };

    /// <summary>
    /// 결과를 한 줄로 알린다. 저장소와 다른 출력은 표준 오류로 알린다. 받은 액션과 다른 액션의 이름은 빌드마다 <c>&lt;출력&gt;/compile-store.log</c>에 쌓인다.
    /// </summary>
    public void Announce()
    {
        Console.WriteLine(Report.Summary(settings.Mode));
        if (Stopped)
        {
            Console.Error.WriteLine($"Compile store: not used for the rest of this build after {MaximumErrorsInRow} file errors in a row ({settings.Directory})");
        }

        if (store.Full)
        {
            Console.WriteLine($"Compile store: some new results were not stored because the drive is low on free space ({settings.Directory}; {CompileStoreSettings.MinimumFreeVariable})");
        }

        WriteLog();
        foreach ((string id, string reason) in Report.Differences.OrderBy(pair => pair.Key, StringComparer.Ordinal).Take(MaximumAnnounced))
        {
            Console.Error.WriteLine($"Compile store: a stored result differs from this build's (Docs/Design/BuildReuse section 3.5); {id}: {reason}");
        }
    }

    /// <summary>받은 액션의 이름이 쌓이는 파일이다.</summary>
    public const string LogFileName = "compile-store.log";

    // 넘으면 새로 시작한다. EngineTests 하나를 모두 받은 빌드가 0.2 MiB쯤이다.
    private const long MaximumLogBytes = 16 * 1024 * 1024;

    private const int MaximumAnnounced = 5;

    private void WriteLog()
    {
        string path = Path.Combine(request.OutputDirectory, LogFileName);
        try
        {
            if (new FileInfo(path) is { Exists: true, Length: > MaximumLogBytes })
            {
                File.Delete(path);
            }

            File.AppendAllLines(path, [$"{DateTime.UtcNow:yyyy-MM-ddTHH:mm:ssZ} {Report.Summary(settings.Mode)}", .. Report.RestoredActions.Select(id => "  restored: " + id),
                .. Report.Differences.OrderBy(pair => pair.Key, StringComparer.Ordinal).Select(pair => $"  different: {pair.Key}: {pair.Value}")]);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"Compile store: cannot write {LogFileName}: {error.Message}");
        }
    }

    private bool Stopped => Volatile.Read(ref errorsInRow) >= MaximumErrorsInRow;

    private bool Current(DependencyEntry dependency)
    {
        try
        {
            return inputs.Exists(dependency.Path) && !inputs.IsProduced(dependency.Path) && inputs.Content(dependency.Path) == dependency.Hash;
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException)
        {
            return false;
        }
    }

    private bool PublishOne(Pending item)
    {
        NativeAction action = item.Action;
        IReadOnlyList<DependencyEntry>? recorded = DependencyRecord.Read(action.DependencyRecord!);
        if (recorded is null)
        {
            return false;
        }

        // PCH가 연 파일은 1차 key가 이미 대신한다. 소비 단위마다 같은 목록 천여 줄을 적지 않는다.
        IReadOnlyList<DependencyEntry>? pch = PchOf(action) is NativeAction used ? Context(used)?.Dependencies : null;
        bool withPch = pch is not null && !pch.Except(recorded).Any();
        var outputs = new List<StoredOutput>();
        for (int index = 0; index < action.Outputs.Count; ++index)
        {
            string output = action.Outputs[index];
            if (NativeToolchains.PathComparer.Equals(output, action.DependencyRecord))
            {
                continue;
            }

            if (NamesWorkspace(output))
            {
                Report.Refuse();
                return false;
            }

            if (store.AddBlob(index, output, inputs.Content(output)) is not StoredOutput blob)
            {
                return false;
            }

            outputs.Add(blob);
        }

        DependencyEntry[] dependencies = [.. (withPch ? recorded.Except(pch!) : recorded)
            .Select(entry => entry with { Path = workspace.Normalize(entry.Path) }).OrderBy(entry => entry.Path, StringComparer.Ordinal)];
        IncludeState state = Map(item.Includes, workspace.Normalize);
        bool added = false;
        foreach (string key in item.Keys)
        {
            added |= store.AddEntry(new(key, withPch, dependencies, state, outputs, workspace.Normalize(item.StdOut), workspace.Normalize(item.StdErr)));
        }

        return added;
    }

    /// <summary>
    /// 1차 key다: 지역 증분 key(<see cref="NativeAction.Key(string, BuildInputs)"/>)와 같은 값을 작업 사본의 경로를 바꾼 철자로 담는다. 정할 수 없으면
    /// null이고 그 액션은 저장소를 쓰지 않는다.
    /// </summary>
    internal string? KeyOf(NativeAction action) => KeyOf(action, false, out _);

    // modules면 다른 모듈의 API 매크로와 include 디렉터리를 담지 않는다(Docs/Design/BuildReuse 11.2절). PCH 액션에는 쓰지 않는다: 이 key가 PCH의 정체다.
    private string? KeyOf(NativeAction action, bool modules, out PchContext? pch)
    {
        pch = null;
        // 출력 폴더의 이름은 생성 소스의 상대 경로와 생성 헤더의 디버그 정보에 남는다. 이름이 다르면 object도 다르다.
        var tokens = new List<string> { modules ? ModuleKeyFormat : KeyFormat, toolchainKey, workspace.Relative(workspace.Output), action.Kind, action.Id, action.Tool, "inputs" };
        foreach (string input in action.Inputs)
        {
            tokens.Add(workspace.Normalize(input));
            if (!inputs.IsProduced(input))
            {
                tokens.Add(modules && ModuleCheck.IsDefinitions(action, input) ? includes.Modules!.Rest(action) : inputs.Content(input));
                continue;
            }

            // .pch에는 작업 사본의 절대 경로가 들어 있어 내용이 작업 사본마다 다르다. 만든 입력으로 대신한다.
            if (!producers.TryGetValue(input, out NativeAction? producer) || producer.Kind != "Pch" || Context(producer) is not PchContext context)
            {
                return null;
            }

            pch = context;
            tokens.Add(context.Digest);
        }

        tokens.Add("declared");
        foreach (string declared in action.DeclaredInputs.Distinct(NativeToolchains.PathComparer))
        {
            tokens.Add(workspace.Normalize(declared));
            tokens.Add(PathProbe.IsFile(declared) ? inputs.Content(declared) : inputs.Declared(declared));
        }

        // include 디렉터리는 순서까지 인자에 있다. 소스 옆처럼 인자에 없는 것도 있어 따로 적는다.
        tokens.Add("directories");
        tokens.AddRange((modules ? [] : action.HeaderDirectories).Select(workspace.Normalize));
        tokens.Add("identity");
        tokens.AddRange(action.Identity.Select(workspace.Normalize));
        tokens.Add("arguments");
        // 정의와 모듈이 준 인자에는 절대 경로가 없다(InputValidation이 거부한다). 남는 경로는 빌드가 넣은 include 폴더와 접두 매핑이다.
        tokens.AddRange((modules ? ModuleCheck.OtherArguments(action.Arguments) : action.Arguments).Select(workspace.Normalize));
        return Fingerprints.Strings(tokens);
    }

    // object에 이 작업 사본의 경로가 글자로 들어 있는가. 경로에 기대지 않게 만든 object에는 없어야 하고, 있으면 다른 작업 사본이 받으면 안 된다.
    private bool NamesWorkspace(string file)
    {
        byte[] bytes = File.ReadAllBytes(file);
        return rootSpellings.Any(spelling => bytes.AsSpan().IndexOf(spelling) >= 0);
    }

    private static byte[][] Spellings(string root)
    {
        string[] texts = [.. new[] { root, root.Replace('\\', '/'), root.Replace(@"\", @"\\") }.Distinct(StringComparer.Ordinal)];
        return [.. texts.SelectMany(text => new[] { System.Text.Encoding.UTF8.GetBytes(text), System.Text.Encoding.Unicode.GetBytes(text) })];
    }

    private NativeAction? PchOf(NativeAction action) =>
        action.Inputs.Select(input => producers.GetValueOrDefault(input)).FirstOrDefault(producer => producer?.Kind == "Pch");

    // PCH 액션이 끝난 뒤에만 부른다(소비 단위의 선행 액션이다).
    private PchContext? Context(NativeAction pch) => pchs.GetOrAdd(pch.Id, _ => new(() =>
    {
        IReadOnlyList<DependencyEntry>? dependencies = DependencyRecord.Read(pch.DependencyRecord!);
        if (dependencies is null || KeyOf(pch, false, out PchContext? nested) is not string key || nested is not null)
        {
            return null;
        }

        // 같은 입력이라도 작업 사본에 따라 다른 헤더가 열리거나 __has_include의 답이 다를 수 있다.
        IncludeState state = includes.Capture(pch, dependencies);
        return state.Names == IncludeState.Unknown ? null : new(Fingerprints.Strings([key,
            .. dependencies.SelectMany(entry => new[] { workspace.Normalize(entry.Path), entry.Hash }).Chunk(2).OrderBy(pair => pair[0], StringComparer.Ordinal).SelectMany(pair => pair),
            "asked", .. state.Asked.OrderBy(pair => pair.Key, StringComparer.Ordinal).SelectMany(pair => new[] { pair.Key, string.Join('\n', pair.Value.Select(workspace.Normalize)) }),
            "names", state.Names ?? ""]), dependencies);
    })).Value;

    private static IncludeState Map(IncludeState state, Func<string, string> change) => state with
    {
        Rivals = [.. state.Rivals.Select(change).Order(StringComparer.Ordinal)],
        Asked = new SortedDictionary<string, IReadOnlyList<string>>(state.Asked.ToDictionary(pair => pair.Key,
            pair => (IReadOnlyList<string>)[.. pair.Value.Select(change).Order(StringComparer.Ordinal)]), StringComparer.Ordinal),
        Reason = state.Reason is null ? null : change(state.Reason),
        Modules = state.Modules is null ? null : state.Modules with { Folders = [.. state.Modules.Folders.Select(change)] }
    };

    private static int IndexOf(NativeAction action, string output)
    {
        for (int index = 0; index < action.Outputs.Count; ++index)
        {
            if (NativeToolchains.PathComparer.Equals(action.Outputs[index], output))
            {
                return index;
            }
        }

        return -1;
    }

    // 저장소의 실패는 없는 것과 같다. 잇따른 실패만 세어 저장소를 그만 쓴다.
    private T Attempt<T>(Func<T> work, T failed, bool publishing = false)
    {
        long started = TimeProvider.System.GetTimestamp();
        try
        {
            T result = work();
            Volatile.Write(ref errorsInRow, Stopped ? MaximumErrorsInRow : 0);
            return result;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Report.Error();
            Interlocked.Increment(ref errorsInRow);
            return failed;
        }
        finally
        {
            Report.Spend(TimeProvider.System.GetElapsedTime(started), publishing);
        }
    }
}
