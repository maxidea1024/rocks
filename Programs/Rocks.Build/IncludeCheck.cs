using System.Collections.Concurrent;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 정밀 include 검증이다(Docs/Design/BuildReuse 10장). 컴파일할 때의 include 상태를 남기고(<see cref="Capture"/>), 다음 빌드에서 그 번역 단위의
/// include 결과를 바꿀 수 있는 파일이 새로 생겼는지 본다(<see cref="Difference"/>). 연 파일의 내용은 의존 기록이 따로 확인한다. 빌드 하나
/// 동안만 쓰고, 여러 스레드가 함께 불러도 된다. 사용 예:
/// <code>
/// IncludeState state = check.Capture(action, dependencies);                 // 컴파일한 뒤
/// string? changed = check.Difference(action, dependencies, state);          // 다음 빌드. null이면 그대로다
/// </code>
/// </summary>
internal sealed class IncludeCheck
{
    public const string LogFileName = "include-check.log";

    private const int MaxAnnounced = 5;

    private const int MaxLogged = 50;

    // 찾는 자리 하나다. First와 Last는 명령줄 include 디렉터리에서의 가장 앞과 가장 뒤의 순서다(상위 폴더로 넓힌 자리도 원래 순서를 갖는다. 없으면
    // -1). Early는 새 파일이 여기 생기면 순서와 무관하게 먼저 찾아질 수 있는가다: 연 파일의 디렉터리(따옴표 include의 스택)이거나 상위 폴더로
    // 넓힌 자리다. Listed는 명령줄에 그대로 적힌 자리인가다.
    private readonly record struct Place(int First, int Last, bool Early, bool Listed);

    // 순서가 있는 /I·-I가 아닌 include 탐색 인자다. 찾는 순서를 알 수 없으므로 이름 목록도 함께 본다.
    private static readonly string[] OtherSearchArguments =
        ["-isystem", "-iquote", "-idirafter", "-iprefix", "-iwithprefix", "-iframework", "-ivfsoverlay", "-F", "/imsvc", "-imsvc", "/external:", "-external:", "/clang:-i"];

    // 견줄 수 있는 종류의 액션 수다(Applies).
    private readonly int applicable;

    private readonly Lazy<IncludeInventory> inventory;

    private readonly Lazy<ToolchainHeaders> toolchainHeaders;

    private readonly Func<string, string> readText;

    private readonly ConcurrentDictionary<string, Lazy<IncludeFeatures>> features = new(IncludeInventory.Names);

    private readonly ConcurrentDictionary<string, string[]> hiding = new(IncludeInventory.Names);

    private readonly ConcurrentDictionary<string, string> folders = new(StringComparer.Ordinal);

    // 이름 목록의 해시에 적는 디렉터리의 철자다. 작업 사본의 자리를 바꿔 적으면 다른 작업 사본이 같은 값을 얻는다(공유 저장소).
    private readonly Func<string, string> spelling;

    public IncludeCheck(NativeIncludeCheck mode, NativePlan plan, NativeToolchain toolchain, string root, string output, Func<string, string>? readText = null,
        NativeModuleReuse modules = NativeModuleReuse.Off)
    {
        spelling = new WorkspacePaths(root, output).Normalize;
        Mode = mode;
        this.readText = readText ?? File.ReadAllText;
        Modules = mode == NativeIncludeCheck.On && modules != NativeModuleReuse.Off ? new(modules, this.readText) : null;
        applicable = plan.Actions.Count(Applies);
        inventory = new(() =>
        {
            string[] generated = [.. plan.Actions.Where(action => action.Kind == "Ispc").SelectMany(action => action.Outputs)];
            IEnumerable<string> beside = plan.GeneratedFiles.Select(file => file.Path).Concat(plan.UnityBatches.Select(batch => batch.File)).Concat(generated)
                .Concat(plan.Actions.Select(action => action.Source).OfType<string>()).Select(path => Path.GetDirectoryName(path)!);
            return new(plan.Actions.SelectMany(action => action.HeaderDirectories).Concat(beside.Where(PathProbe.IsDirectory)).Distinct(IncludeInventory.Names), generated, output);
        });
        toolchainHeaders = new(() => ToolchainHeaders.Of(toolchain));
    }

    public NativeIncludeCheck Mode { get; }

    /// <summary>모듈이 늘어도 다시 쓰는 판정이다(Docs/Design/BuildReuse 11장). 쓰지 않는 빌드에서는 null이다.</summary>
    public ModuleCheck? Modules { get; }

    /// <summary>이 빌드에서 견준 결과다.</summary>
    public IncludeCheckReport Report { get; } = new();

    /// <summary>
    /// 빌드가 쓸 검증을 만들고 이름 목록을 읽는다(컴파일이 시작되기 전에 부른다). 껐으면 null이다. 그림자 방식은 빌드를 실패시키지 않으므로, 목록을 읽지 못하면
    /// 알리고 null을 돌려준다.
    /// </summary>
    /// <exception cref="IOException">켠 방식에서 목록을 읽을 수 없다(<see cref="UnauthorizedAccessException"/>도 그대로 나간다).</exception>
    public static IncludeCheck? Start(NativeIncludeCheck mode, NativePlan plan, NativeToolchain toolchain, string root, string output,
        NativeModuleReuse modules = NativeModuleReuse.Off)
    {
        if (mode == NativeIncludeCheck.Off)
        {
            Console.WriteLine($"Include check (off): not run in this build ({NativeIncludeChecks.Variable})");
            return null;
        }

        try
        {
            var check = new IncludeCheck(mode, plan, toolchain, root, output, null, modules);
            check.Prepare();
            return check;
        }
        catch (Exception error) when (mode == NativeIncludeCheck.Shadow && error is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine("Include check: skipped for this build because the include directories could not be read: " + error.Message);
            return null;
        }
    }

    /// <summary>이름 목록을 지금 읽는다.</summary>
    internal void Prepare()
    {
        _ = inventory.Value;
        _ = toolchainHeaders.Value;
    }

    /// <summary>
    /// 견준 결과를 알린다: 한 줄 요약, 새 판정이 틀린 액션(표준 오류), 그리고 빌드마다 쌓이는 <c>&lt;출력&gt;/include-check.log</c>. 문제가 없어도 견준
    /// 수를 알린다. 검증이 돌지 않은 빌드와 구별하기 위해서다. 견줄 종류의 액션이 없는 빌드에서만 아무것도 하지 않는다. <paramref name="stable"/>이 거짓이면 도는 중에 입력이 바뀐 빌드라 차이가 판정 때문인지 알 수 없다.
    /// </summary>
    public void Announce(string output, bool stable)
    {
        if (applicable == 0)
        {
            return;
        }

        string summary = Report.Summary(Mode, applicable) + (stable ? "" : "; not counted because the inputs changed during the build");
        Console.WriteLine(summary);
        string[] wrong = [.. Report.Differences.OrderBy(pair => pair.Key, StringComparer.Ordinal).Select(pair => $"wrong: {pair.Key}: {pair.Value}")];
        string[] modules = AnnounceModules(stable);
        if (stable)
        {
            foreach (string line in wrong.Take(MaxAnnounced))
            {
                Console.Error.WriteLine("Include check: the new check would have reused a stale result (Docs/Design/BuildReuse section 10.6); " + line);
            }
        }

        try
        {
            File.AppendAllLines(Path.Combine(output, LogFileName), [$"{DateTime.UtcNow:yyyy-MM-ddTHH:mm:ssZ} {summary}", .. wrong.Select(line => "  " + line),
                .. Report.Stricter.OrderBy(pair => pair.Key, StringComparer.Ordinal).Take(MaxLogged).Select(pair => $"  stricter: {pair.Key}: {pair.Value}"), .. modules]);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.Error.WriteLine($"Include check: cannot write {LogFileName}: {error.Message}");
        }
    }

    // 로그에 적을 줄이다. 모듈 때문에 다시 쓰거나 견준 것이 없는 빌드에서는 비어 있다.
    private string[] AnnounceModules(bool stable)
    {
        if (Modules is not { } check || (check.Report.Reused == 0 && check.Report.Avoidable == 0 && check.Report.Differences.Count == 0))
        {
            return [];
        }

        string summary = check.Report.Summary(check.Mode) + (stable ? "" : "; not counted because the inputs changed during the build");
        Console.WriteLine(summary);
        string[] wrong = [.. check.Report.Differences.OrderBy(pair => pair.Key, StringComparer.Ordinal).Select(pair => $"wrong: {pair.Key}: {pair.Value}")];
        foreach (string line in stable ? wrong.Take(MaxAnnounced) : [])
        {
            Console.Error.WriteLine("Module reuse: the check would have reused a stale result (Docs/Design/BuildReuse section 11.7); " + line);
        }

        return ["  " + summary, .. wrong.Select(line => "    " + line)];
    }

    /// <summary>이 액션의 include 결과를 확인할 수 있는가다(컴파일러가 연 파일의 기록이 있는 액션).</summary>
    public static bool Applies(NativeAction action) => action.DependencyRecord is not null && action.HeaderDirectories.Count != 0;

    /// <summary>
    /// 지금의 include 상태다. <paramref name="started"/>는 컴파일을 시작한 때다(UTC). 그 뒤에 처음 보았거나, 쓰였거나, 사라진 파일은 "그때 있던 것"으로
    /// 적지 않는다. 옛 기록을 옮길 때는 null이다. 그때는 지금 있는 것을 적되, 이름 목록이 보지 못하면서 컴파일한 때보다 새로울 수 있는 파일은 뺀다.
    /// 파일을 읽지 못하면 <see cref="IncludeState.Unknown"/>이다.
    /// </summary>
    public IncludeState Capture(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, DateTime? started = null)
    {
        try
        {
            return CaptureNow(action, dependencies, started);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return IncludeState.Unreadable(error.Message);
        }
    }

    private IncludeState CaptureNow(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, DateTime? started)
    {
        IncludeInventory files = inventory.Value;
        int steps = 0;
        string? reason = null;
        var asked = new SortedSet<string>(StringComparer.Ordinal);
        foreach (DependencyEntry dependency in dependencies)
        {
            IncludeFeatures found = Features(dependency.Path);
            steps = Math.Max(steps, found.ParentSteps);
            asked.UnionWith(found.Asked);
            reason ??= found.Unpredictable is null ? null : $"{Path.GetFileName(dependency.Path)}: {found.Unpredictable}";
        }

        reason ??= action.Arguments.FirstOrDefault(argument => OtherSearchArguments.Any(prefix => argument.StartsWith(prefix, StringComparison.Ordinal)));
        string? names = reason is null ? null : NamesOf(action, dependencies);
        if (names is not null && started is DateTime start && Beside(dependencies).FirstOrDefault(directory => !files.Settled(directory, start)) is string changing)
        {
            return IncludeState.Unreadable($"{changing} changed while the action was running");
        }

        string[] opened = Opened(action, dependencies);
        Dictionary<string, Place> places = Places(action, opened, steps);
        // 이름 목록이 같다고 확인한 것은 목록에 드는 파일뿐이다. 그 밖의 것은 컴파일이 이보다 먼저 시작했을 리 없는 때보다 오래돼야 그때도 있던 것이다.
        DateTime? oldest = started is null ? File.GetLastWriteTimeUtc(action.DependencyRecord!) - Executor.ActionTimeLimit.Maximum : null;
        bool Stood(string path) => files.StoodSince(path, started) && (oldest is not DateTime limit || files.IsProduced(path) || InNameList(action, path) || !AppearedSince(path, limit));
        var answers = new Dictionary<string, IReadOnlyList<string>>(StringComparer.Ordinal);
        foreach (string name in asked)
        {
            string[] candidates = Candidates(name, places);
            string[] found = [.. candidates.Where(files.HasFile)];
            string? moving = started is not DateTime moment ? null
                : found.FirstOrDefault(path => !files.StoodSince(path, moment)) ?? candidates.Select(IncludeInventory.Parent).OfType<string>().FirstOrDefault(directory => !files.Settled(directory, moment));
            if (moving is not null)
            {
                return IncludeState.Unreadable($"{moving} changed while the action was running");
            }

            answers.Add(name, [.. found.Where(Stood)]);
        }

        var state = new IncludeState(steps, [.. Rivals(action, opened, places).Where(Stood).Order(StringComparer.Ordinal)], answers, names, reason);
        return Modules?.Covers(action) == true ? state with { Modules = Modules.Capture(action, opened, state) } : state;
    }

    /// <summary>
    /// 기록할 때와 달라져 다시 컴파일해야 하는 첫 이유다. 없으면 null이다. <paramref name="dependencies"/>의 내용은 이미 확인된 것이어야 한다(내용이
    /// 같으므로 철자는 다시 읽지 않는다). 확인하지 못한 것도 이유다.
    /// </summary>
    public string? Difference(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, IncludeState recorded)
    {
        try
        {
            return DifferenceNow(action, dependencies, recorded);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return "the include directories could not be read: " + error.Message;
        }
    }

    /// <summary>
    /// 새 판정이 없던 때의 기록에 <see cref="IncludeState.Modules"/>를 더한다. <see cref="Difference"/>가 null이고 선언 입력 key가 같은 기록이어야 한다. 그러면 연
    /// 파일, 인자, 정의 헤더가 컴파일할 때와 같으므로 지금의 값이 그때의 값이다. 쓰지 않는 액션이거나 읽지 못하면 null이다.
    /// </summary>
    public IncludeState? WithModules(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, IncludeState recorded)
    {
        try
        {
            return Modules?.Covers(action) == true ? recorded with { Modules = Modules.Capture(action, Opened(action, dependencies), recorded) } : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>다른 모듈에서 받은 것이 기록할 때와 달라져 다시 컴파일해야 하는 첫 이유다. 없으면 null이다.</summary>
    public string? ModuleDifference(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, IncludeState recorded)
    {
        try
        {
            return recorded.Modules is null || Modules is null ? "the modules were not recorded" : Modules.Difference(action, Opened(action, dependencies), recorded, recorded.Modules);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return "the definitions header could not be read: " + error.Message;
        }
    }

    private string? DifferenceNow(NativeAction action, IReadOnlyList<DependencyEntry> dependencies, IncludeState recorded)
    {
        if (recorded.Names == IncludeState.Unknown)
        {
            return recorded.Reason ?? "the include state was not recorded";
        }

        if (recorded.Names is not null && NamesOf(action, dependencies) != recorded.Names)
        {
            return $"a file name changed in the include directories ({recorded.Reason})";
        }

        string[] opened = Opened(action, dependencies);
        Dictionary<string, Place> places = Places(action, opened, recorded.ParentSteps);
        foreach (string rival in Rivals(action, opened, places))
        {
            if (!recorded.Rivals.Contains(rival, IncludeInventory.Names))
            {
                return "a new file can be included instead: " + rival;
            }
        }

        foreach ((string name, IReadOnlyList<string> found) in recorded.Asked)
        {
            if (!SameFiles([.. Candidates(name, places).Where(inventory.Value.HasFile)], found))
            {
                return $"the files that __has_include of {name} can find changed";
            }
        }

        return null;
    }

    /// <summary>
    /// 다시 쓸 수 있다고 본 액션을 실제로 다시 돌린 결과와 견준다(Docs/Design/BuildReuse 10.6절). 인자와 소스가 같으므로 연 파일의 목록과 내용,
    /// <c>__has_include</c>가 찾는 파일이 같으면 컴파일러가 본 것이 같다.
    /// </summary>
    public void Compare(NativeAction action, AvoidableRun before, IncludeState after, long milliseconds, string? objectHash = null)
    {
        // 정의 헤더와 인자가 바뀐 것은 연 파일이 같아도 결과가 다를 수 있다. object를 견준다(11.7절).
        if (before.ObjectHash is string expected)
        {
            if (objectHash == expected)
            {
                Modules!.Report.Confirm(action.Id, milliseconds);
            }
            else
            {
                Modules!.Report.Differ(action.Id, $"{Path.GetFileName(action.Outputs[0])} changed");
            }

            return;
        }

        IReadOnlyList<DependencyEntry> opened = DependencyRecord.Read(action.DependencyRecord!) ?? [];
        string? difference = before.Dependencies.Except(opened).Select(entry => "no longer opens " + entry.Path)
            .Concat(opened.Except(before.Dependencies).Select(entry => "now opens " + entry.Path))
            .Concat(before.Includes.Asked.Where(pair => after.Asked.TryGetValue(pair.Key, out IReadOnlyList<string>? now) && !SameFiles(now, pair.Value))
                .Select(pair => "__has_include of " + pair.Key))
            .FirstOrDefault();
        if (difference is null)
        {
            Report.Confirm(action.Id, milliseconds);
        }
        else
        {
            Report.Differ(action.Id, difference);
        }
    }

    private IncludeFeatures Features(string path) => features.GetOrAdd(path,
        // 잠긴 파일은 곧 풀릴 수 있다. 읽지 못한 것은 기억하지 않는다.
        key => new(() =>
        {
            string text = readText(key);
            Modules?.Remember(key, text);
            return IncludeFeatures.Read(text);
        }, LazyThreadSafetyMode.PublicationOnly)).Value;

    private string Folder(string path) => folders.GetOrAdd(path, key => IncludeInventory.Parent(key)!);

    private static bool SameFiles(IReadOnlyList<string> left, IReadOnlyList<string> right) => left.Count == right.Count && left.All(path => right.Contains(path, IncludeInventory.Names));

    // 컴파일러가 연 파일이다. 이 빌드가 만드는 헤더(ISPC)는 의존 기록에 없고 선언 입력으로 있다.
    private string[] Opened(NativeAction action, IReadOnlyList<DependencyEntry> dependencies) =>
        [.. dependencies.Select(dependency => dependency.Path), .. action.DeclaredInputs.Where(inventory.Value.IsProduced)];

    private Dictionary<string, Place> Places(NativeAction action, string[] opened, int parentSteps)
    {
        var places = new Dictionary<string, Place>(IncludeInventory.Names);
        void Add(string directory, int order, bool stack)
        {
            string? place = directory;
            for (int step = 0; step <= parentSteps && place is not null; ++step, place = IncludeInventory.Parent(place))
            {
                bool early = stack || step != 0;
                bool listed = order >= 0 && step == 0;
                places[place] = !places.TryGetValue(place, out Place known) ? new(order, order, early, listed)
                    : new(known.First < 0 ? order : order < 0 ? known.First : Math.Min(known.First, order), Math.Max(known.Last, order), known.Early || early, known.Listed || listed);
            }
        }

        int order = 0;
        for (int index = 0; index < action.Arguments.Count; ++index)
        {
            string argument = action.Arguments[index];
            if (argument is "-I" or "/I")
            {
                if (++index < action.Arguments.Count)
                {
                    Add(IncludeInventory.Trim(action.Arguments[index]), order++, false);
                }
            }
            else if (argument.StartsWith("-I", StringComparison.Ordinal) || argument.StartsWith("/I", StringComparison.Ordinal))
            {
                Add(IncludeInventory.Trim(argument[2..]), order++, false);
            }
        }

        foreach (string path in opened)
        {
            Add(Folder(path), -1, true);
        }

        return places;
    }

    // 자리 candidate의 파일이 자리 current에서 찾은 파일보다 먼저 찾아질 수 있는가다. listed는 그 파일이 명령줄에 적힌 자리 아래에 있는가다. 아니면
    // 툴체인 소유로 알려지지 않은 컴파일러 기본 폴더에서 찾았을 수 있고, 그 폴더는 명령줄의 모든 자리보다 뒤다.
    private static bool Precedes(Place candidate, Place current, bool listed) =>
        candidate.Early || !listed || (candidate.First >= 0 && candidate.First < current.Last);

    // 이 파일이 명령줄에 적힌 include 디렉터리 아래에 있는가다.
    private static bool Listed(string path, Dictionary<string, Place>.AlternateLookup<ReadOnlySpan<char>> places)
    {
        for (int end = path.LastIndexOf(Path.DirectorySeparatorChar); end > 0; end = path.LastIndexOf(Path.DirectorySeparatorChar, end - 1))
        {
            if (places.TryGetValue(path.AsSpan(0, end), out Place place) && place.Listed)
            {
                return true;
            }
        }

        return false;
    }

    private HashSet<string> Rivals(NativeAction action, string[] opened, Dictionary<string, Place> places)
    {
        IncludeInventory files = inventory.Value;
        var rivals = new HashSet<string>(IncludeInventory.Names);
        var lookup = places.GetAlternateLookup<ReadOnlySpan<char>>();
        (string Place, SourceDirectory Left)[] uncovered = [.. places.Keys.Select(place => (Place: place, Left: files.Unindexed(place)!)).Where(pair => pair.Left is not null)];
        foreach (string path in opened)
        {
            // 소스 자신은 include로 찾은 파일이 아니다.
            if (action.Source is string source && IncludeInventory.Names.Equals(path, source))
            {
                continue;
            }

            IReadOnlyList<string> named = files.Named(path.AsSpan(path.LastIndexOf(Path.DirectorySeparatorChar) + 1));
            if (uncovered.Length == 0 && (named.Count == 0 || (named.Count == 1 && IncludeInventory.Names.Equals(named[0], path))))
            {
                continue;
            }

            bool listed = Listed(path, lookup);
            foreach (string other in named)
            {
                if (!IncludeInventory.Names.Equals(other, path) && Rival(path, other, listed, lookup) && files.HasFile(other))
                {
                    rivals.Add(other);
                }
            }

            if (uncovered.Length != 0)
            {
                ProbeUncovered(path, uncovered, listed, places, rivals);
            }
        }

        foreach (string place in places.Keys)
        {
            rivals.UnionWith(Hiding(place));
        }

        rivals.ExceptWith(opened);
        return rivals;
    }

    // 두 경로가 같은 철자로 적힐 수 있고(끝에서부터 같은 부분을 뗀 나머지가 둘 다 찾는 자리) other가 먼저인 자리에 있는가다.
    private static bool Rival(string path, string other, bool listed, Dictionary<string, Place>.AlternateLookup<ReadOnlySpan<char>> places)
    {
        int left = path.Length;
        int right = other.Length;
        while (true)
        {
            int leftStart = path.LastIndexOf(Path.DirectorySeparatorChar, left - 1);
            int rightStart = other.LastIndexOf(Path.DirectorySeparatorChar, right - 1);
            if (leftStart <= 0 || rightStart <= 0 || !IncludeInventory.Names.Equals(path[leftStart..left], other[rightStart..right]))
            {
                return false;
            }

            if (places.TryGetValue(other.AsSpan(0, rightStart), out Place candidate) && places.TryGetValue(path.AsSpan(0, leftStart), out Place current) &&
                Precedes(candidate, current, listed))
            {
                return true;
            }

            left = leftStart;
            right = rightStart;
        }
    }

    // 목록에 없는 자리는 이름으로 찾을 수 없으므로, 이 파일의 철자가 될 수 있는 끝부분마다 그 자리에 물어본다. 바로 아래의 이름부터 보면 거의 모두
    // 걸러진다(번역 단위마다 수천 번 묻는다).
    private void ProbeUncovered(string path, (string Place, SourceDirectory Left)[] uncovered, bool listed, Dictionary<string, Place> places, HashSet<string> rivals)
    {
        for (string? place = Folder(path); place is not null; place = IncludeInventory.Parent(place))
        {
            if (!places.TryGetValue(place, out Place current))
            {
                continue;
            }

            string spelling = path[place.Length..];
            int next = spelling.IndexOf(Path.DirectorySeparatorChar, 1);
            string first = next < 0 ? spelling[1..] : spelling[1..next];
            foreach ((string candidate, SourceDirectory left) in uncovered)
            {
                if ((next < 0 ? left.HasFile(first) : left.HasDirectory(first)) && Precedes(places[candidate], current, listed) && !IncludeInventory.Names.Equals(candidate, place) && inventory.Value.HasFile(candidate + spelling))
                {
                    rivals.Add(candidate + spelling);
                }
            }
        }
    }

    // 이 자리에 있으면서 툴체인 헤더와 철자가 같은 파일이다. 툴체인은 늘 마지막이라 모두 툴체인 헤더를 가린다.
    private string[] Hiding(string place) => hiding.GetOrAdd(place, directory =>
    {
        IncludeInventory files = inventory.Value;
        if (files.Directory(directory) is not SourceDirectory listing)
        {
            return [];
        }

        ToolchainHeaders headers = toolchainHeaders.Value;
        string prefix = directory + Path.DirectorySeparatorChar;
        return [.. listing.Files.Where(headers.HasFile).Concat(listing.Directories.SelectMany(child => headers.Under(child.Name)))
            .Select(spelling => prefix + spelling).Where(files.HasFile)];
    });

    // __has_include가 물은 이름을 찾는 모든 자리의 경로다. 하나라도 있는가만 보면, 연 파일의 폴더에만 있어 꺾쇠로는 없던 이름이 include 디렉터리에 생긴 것을
    // 놓친다. 툴체인에 있는지는 보지 않는다(툴체인이 바뀌면 key가 바뀐다).
    private static string[] Candidates(string name, Dictionary<string, Place> places)
    {
        if (name[0] is '/' or '\\' || name.Contains(':', StringComparison.Ordinal))
        {
            return [IncludeInventory.Trim(name)];
        }

        string spelling = Path.DirectorySeparatorChar + name.Replace('/', Path.DirectorySeparatorChar);
        return [.. places.Keys.Select(place => IncludeInventory.Trim(place + spelling)).Distinct(IncludeInventory.Names).Order(StringComparer.Ordinal)];
    }

    // 액션 key의 헤더 이름 목록(Fingerprints.TreeFiles)에 드는 파일인가다.
    private static bool InNameList(NativeAction action, string path) => Fingerprints.HeaderExtensions.Contains(Path.GetExtension(path)) &&
        action.HeaderDirectories.Select(IncludeInventory.Trim).Any(directory => Fingerprints.IsUnder(path, directory) &&
            !path[directory.Length..].Contains(Path.DirectorySeparatorChar + ".", StringComparison.Ordinal));

    // 옮기거나 복사한 파일은 수정 시각이 옛날이므로 만든 시각도 본다.
    private static bool AppearedSince(string path, DateTime moment) => File.GetLastWriteTimeUtc(path) >= moment || File.GetCreationTimeUtc(path) >= moment;

    // 연 파일의 폴더다. 출력 폴더의 것은 빌드가 끝나며 낡은 파일을 지우므로 뺀다(생성 헤더 폴더는 include 디렉터리로 본다).
    private IEnumerable<string> Beside(IReadOnlyList<DependencyEntry> dependencies) => dependencies.Select(dependency => Folder(dependency.Path))
        .Distinct(IncludeInventory.Names).Where(directory => !inventory.Value.IsOutput(directory)).Order(StringComparer.Ordinal);

    private string NamesOf(NativeAction action, IReadOnlyList<DependencyEntry> dependencies)
    {
        IncludeInventory files = inventory.Value;
        IEnumerable<string> directories = action.HeaderDirectories.Select(IncludeInventory.Trim);
        return Fingerprints.Strings([.. directories.SelectMany(directory => new[] { spelling(directory), files.NamesDigest(directory) }), "beside",
            // 연 파일의 폴더는 바로 아래만 본다.
            .. Beside(dependencies).SelectMany(directory => new[] { spelling(directory), files.NamesDigest(directory, false) })]);
    }
}
