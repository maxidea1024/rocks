using System.Collections.Concurrent;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// include 소유 모듈 검사다(Docs/Design/BuildTargets 3.5절 BD11·BS1b). 끝난 컴파일 액션마다 의존 기록(<c>&lt;obj&gt;.deps</c> — 이번 실행에서
/// 게시했거나 증분 검증한 기록)의 헤더가 그 소스에 보이는지 본다. 액션 하나는 <see cref="Check"/>가 보고(여러 스레드가 함께 불러도 된다),
/// 빌드 끝에 <see cref="Collect"/>가 계획 순서로 모은다. 컴파일 전의 사전 검사(<see cref="IncludePreflight"/>)는 같은 소유·보임 규칙을
/// <see cref="ViewOf"/>·<see cref="Judge"/>로 쓴다.
/// <list type="bullet">
/// <item>소유: 경로를 담는 가장 긴 모듈 폴더(<see cref="NativeModuleInput.ModuleDirectory"/>)의 모듈이다(여러 모듈이 같은 폴더면 그 모두 —
/// 하나라도 보이면 된다. 예: Launch 시험 프로그램 셋이 Programs/LaunchTests를 함께 쓴다). 영역은 public include 디렉터리(공개),
/// <c>&lt;폴더&gt;/Tests</c>(시험), 그 밖(비공개)이다. 메타 생성 폴더 <c>&lt;out&gt;/Generated/&lt;M&gt;/Public·Private</c>는 M의 공개·비공개다.
/// 저장소 밖, 출력의 그 밖 파일, 어떤 모듈 폴더에도 없는 경로(서드파티 데이터 라이브러리 등)는 보지 않는다. 서드파티 모듈의 폴더는
/// 라이브러리 폴더다(공개 영역은 manifest include 디렉터리 — BS3a).</item>
/// <item>보임: 모듈 M의 소스에는 M의 세 영역과 M의 컴파일 환경에 보이는 모듈의 공개 영역, 그리고 M의 include 허가 폴더가 보인다(M 자신의
/// include 디렉터리 가운데 다른 모듈 폴더 안의 것 — 규칙이 일부러 보여 주는 비공개 헤더, 예 AsyncCompression의 Compression/Private). 소스
/// 묶음(<see cref="SourceGroup"/>)의 소스에는 묶음을 가진 모듈과 대상 모듈 T의 세 영역, T의 include 허가 폴더, T의 컴파일 환경에 보이는
/// 모듈의 공개·시험 영역, 추가 모듈의 시험 영역과 그 공개 환경의 공개 영역, 내부 모듈의 비공개 영역이 보인다.</item>
/// <item>공유 PCH: 소비 번역 단위는 그 PCH 액션 기록의 경로를 빼고 보고, PCH 액션은 제공 모듈의 공개 환경으로 본다.</item>
/// </list>
/// 공개 헤더 검사 모듈(<see cref="NativeModuleInput.PublicHeaderCheckOf"/>)의 기록으로 대상 모듈의 쓰지 않는 공개 의존을 알린다.
/// </summary>
internal sealed class IncludeOwnership
{
    // 실패 문구에 싣는 위반 줄의 최대 수다(나머지는 수만 적는다).
    public const int MaxReportedViolations = 40;

    /// <summary>소유 영역이다.</summary>
    internal enum Area { Public, Tests, Private }

    /// <summary>헤더를 소유한 모듈(같은 폴더를 쓰는 모듈이 여럿이면 그 모두)과 영역이다.</summary>
    internal sealed record Owner(IReadOnlyList<string> Modules, Area Area)
    {
        public string Name => string.Join("/", Modules);
    }

    /// <summary>위반 전체를 쓰는 파일 이름이다(출력 폴더, 위반이 없으면 지운다).</summary>
    public const string ReportFileName = "include-ownership.txt";

    /// <summary>
    /// 검사 결과다. Violations(앞부분)가 있으면 빌드 실패이고 전체는 ReportPath에 있다. Notices는 쓰지 않는 공개 의존 알림이다(0줄 또는 1줄).
    /// </summary>
    public sealed record Result(IReadOnlyList<string> Violations, int ViolationCount, IReadOnlyList<string> Notices, string ReportPath)
    {
        /// <summary>빌드나 계획을 실패시키는 문구다. 위반이 없으면 null이다.</summary>
        public string? Failure => ViolationCount == 0 ? null
            : $"Include ownership check failed ({ViolationCount} includes of headers the source cannot see; Docs/Design/BuildTargets section 3.5 BS1b):\n" +
                string.Join("\n", Violations) + (ViolationCount > Violations.Count ? $"\n... and {ViolationCount - Violations.Count} more" : "") +
                "\nAll violations: " + ReportPath;
    }

    /// <summary>위반 하나다. Viewer(보는 쪽)와 Header가 같으면 같은 원인이다. Text는 보고하는 한 줄이다.</summary>
    internal sealed record Violation(string Viewer, string Header, string Text);

    /// <summary>보임이 같은 소스들이다(모듈 하나, 소스 묶음 하나, 또는 PCH 하나). Name은 문구에 쓰는 보는 쪽 이름이다.</summary>
    internal sealed class View(string key, string name, Visibility visible)
    {
        public string Key => key;

        public string Name => name;

        public Visibility Visible => visible;
    }

    // 액션 하나의 기록 검사 결과다. Seen은 공개 헤더 검사 액션이 본 소유 모듈이다(쓰지 않는 공개 의존 알림 — 다른 액션은 비어 있다).
    private sealed record ActionCheck(IReadOnlyList<Violation> Violations, IReadOnlyCollection<string> Seen);

    private readonly NativeBuildRequest request;
    private readonly IReadOnlyList<NativeAction> actions;
    private readonly Dictionary<string, NativeModuleInput> modules = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, NativeAction> byId;
    private readonly OwnerMap owners;
    // 보임은 (모듈, 소스 묶음 폴더) 또는 PCH마다 한 번 계산한다.
    private readonly ConcurrentDictionary<string, Lazy<View>> views = new(StringComparer.OrdinalIgnoreCase);
    private readonly ConcurrentDictionary<string, Lazy<ActionCheck>> checks = new(StringComparer.Ordinal);
    // PCH 기록의 경로다(그 PCH를 쓰는 모든 액션이 함께 쓴다).
    private readonly ConcurrentDictionary<string, Lazy<HashSet<string>?>> pchPaths = new(StringComparer.Ordinal);

    public IncludeOwnership(NativeBuildRequest request, IReadOnlyList<NativeAction> actions)
    {
        this.request = request;
        this.actions = actions;
        foreach (NativeModuleInput module in request.Modules)
        {
            modules.TryAdd(module.Name, module);
        }

        owners = new OwnerMap(request, modules);
        byId = actions.ToDictionary(action => action.Id, StringComparer.Ordinal);
    }

    /// <summary>
    /// 이 액션의 소스에 보이는 것이다. 검사하지 않는 액션(컴파일·PCH가 아니거나 의존 기록이 없거나 모르는 모듈)은 null이다.
    /// </summary>
    public View? ViewOf(NativeAction action)
    {
        if (action.Kind is not ("Compile" or "Pch") || action.DependencyRecord is null || !modules.TryGetValue(action.Module, out NativeModuleInput? module))
        {
            return null;
        }

        if (action.Kind == "Pch")
        {
            // 모듈 PCH(PrivatePchHeader — 그 모듈의 컴파일 인자로 만든다)는 모듈의 보임, 공유 PCH는 제공 모듈의 공개 환경(제공 모듈과 그 공개
            // closure의 공개 영역, 제공 모듈 자신은 세 영역)이다. 두 PCH는 Id 모양이 같아 헤더 철자로 가린다.
            return views.GetOrAdd("pch|" + action.Id, key => new(() =>
            {
                bool modulePch = module.PrivatePchHeader is string spelling && action.Source is string header &&
                    header.Replace('\\', '/').EndsWith("/" + spelling.Replace('\\', '/'), StringComparison.OrdinalIgnoreCase);
                return new View(key, (modulePch ? "the PCH of module " : "the shared PCH of module ") + module.Name,
                    modulePch ? Visibility.OfModule(module, modules, owners) : Visibility.OfPublicEnvironment(module, modules));
            })).Value;
        }

        SourceGroup? group = action.SourceMembers.Count == 0 ? null : SourceGroups.Of(module, action.SourceMembers[0], request.RootDirectory);
        return views.GetOrAdd("module|" + module.Name + "|" + group?.Directory, key => new(() => group is null
            ? new View(key, "module " + module.Name, Visibility.OfModule(module, modules, owners))
            : new View(key, $"the {group.Target} source group of module {module.Name}", Visibility.OfGroup(module, group, modules, owners)))).Value;
    }

    /// <summary><paramref name="path"/>가 이 소스들에 보이지 않으면 그 소유다. 보이거나 소유가 없는 경로면 null이다.</summary>
    public Owner? Judge(View view, string path) =>
        owners.Of(path) is { } owner && !view.Visible.Grants(path) && !view.Visible.Allows(owner) ? owner : null;

    /// <summary>위반 한 줄이다. <paramref name="chain"/>은 소스와 헤더 사이의 헤더들이다(사전 검사만 안다).</summary>
    public Violation Describe(string subject, string path, Owner owner, View view, IReadOnlyList<string> chain)
    {
        string header = Display(path);
        return new(view.Name, header, $"{subject}: includes {header}, which is in the {owner.Area.ToString().ToLowerInvariant()} area of module " +
            $"{owner.Name}; it is not visible to {view.Name}{(chain.Count == 0 ? "" : " (via " + string.Join(" -> ", chain) + ")")}.");
    }

    /// <summary>
    /// 끝난 액션 하나의 의존 기록을 검사해 위반을 돌려준다(같은 액션은 한 번만 읽는다). 이 액션이 쓰는 PCH 액션도 끝나 있어야 한다. 기록이
    /// 없거나 깨졌으면 검사를 건너뛰지 않고 위반이다.
    /// </summary>
    public IReadOnlyList<Violation> Check(NativeAction action) => Checked(action).Violations;

    private ActionCheck Checked(NativeAction action) => checks.GetOrAdd(action.Id, _ => new(() => Examine(action))).Value;

    private ActionCheck Examine(NativeAction action)
    {
        if (ViewOf(action) is not { } view)
        {
            return new([], []);
        }

        if (DependencyRecord.Read(action.DependencyRecord!) is not { } entries)
        {
            return new([new(view.Name, action.DependencyRecord!, $"{action.Id}: the dependency record {action.DependencyRecord} is missing or unreadable, " +
                "so its includes cannot be checked.")], []);
        }

        // 공유 PCH 입력은 PCH 액션이 따로 본다.
        HashSet<string>[] excluded = [.. action.Dependencies.Select(PchPaths).OfType<HashSet<string>>()];
        bool headerCheck = action.Kind == "Compile" && modules[action.Module].PublicHeaderCheckOf is not null;
        string subject = action.Kind == "Pch" || action.SourceMembers.Count == 0 ? action.Id : Display(action.SourceMembers[0]);
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var violations = new List<Violation>();
        foreach (string path in entries.Select(entry => entry.Path))
        {
            if (excluded.Any(paths => paths.Contains(path)) || owners.Of(path) is not { } owner || view.Visible.Grants(path))
            {
                continue;
            }

            if (headerCheck)
            {
                seen.UnionWith(owner.Modules);
                seen.UnionWith(owners.PublicOwnersOutsideFolders(path));
            }

            if (!view.Visible.Allows(owner))
            {
                violations.Add(Describe(subject, path, owner, view, []));
            }
        }

        return new(violations, seen);
    }

    // id가 PCH 액션이면 그 기록의 경로다. 아니거나 기록이 없으면 null이다.
    private HashSet<string>? PchPaths(string id) => pchPaths.GetOrAdd(id, key => new(() =>
        byId.TryGetValue(key, out NativeAction? action) && action.Kind == "Pch" && action.DependencyRecord is string path && DependencyRecord.Read(path) is { } entries
            ? entries.Select(entry => entry.Path).ToHashSet(NativeToolchains.PathComparer) : null)).Value;

    /// <summary>
    /// 빌드의 결과를 모은다. <paramref name="preflight"/>는 사전 검사의 위반, <paramref name="finished"/>는 성공한 액션의 Id다. 위반은 사전 검사
    /// 다음에 계획 순서로 놓고 사전 검사가 이미 말한 것(보는 쪽과 헤더가 같은 것)은 뺀다. 위반이 있으면 보고 파일을 쓰고 없으면 지운다. 쓰지
    /// 않는 공개 의존 알림은 모든 액션이 끝난 빌드(<paramref name="complete"/>)만 낸다.
    /// </summary>
    public Result Collect(IReadOnlyList<Violation> preflight, IReadOnlySet<string> finished, bool complete)
    {
        var reported = preflight.Select(violation => (violation.Viewer, violation.Header)).ToHashSet();
        string[] violations =
        [
            .. preflight.Select(violation => violation.Text),
            .. actions.Where(action => finished.Contains(action.Id)).SelectMany(Check)
                .Where(violation => !reported.Contains((violation.Viewer, violation.Header))).Select(violation => violation.Text)
        ];
        string report = Path.Combine(request.OutputDirectory, ReportFileName);
        if (violations.Length == 0)
        {
            File.Delete(report);
        }
        else
        {
            AtomicFile.WriteIfChanged(report, string.Join("\n", violations) + "\n");
        }

        return new([.. violations.Take(MaxReportedViolations)], violations.Length, complete ? UnusedPublicDependencies() : [], report);
    }

    // 쓰지 않는 공개 의존: 공개 헤더 검사 기록에 공개 의존 D가 소유한 헤더가 하나도 없다. 모듈 폴더가 없는 의존(소유를 정할 수 없다)과
    // 서드파티는 빼고, 간접 include도 쓴 것으로 센다. 리플렉션이 없는 모듈 M의 공개 의존 D가 리플렉션 모듈이거나 리플렉션 모듈에 닿으면
    // 리플렉션 등록 사슬이 쓰는 것으로 본다: M의 소비 모듈의 생성 소스가 M을 건너 D 쪽 리플렉션 모듈의 등록 함수를 부르므로(M에는 등록
    // 함수가 없다) 그 모듈이 소비 모듈에 보여야 한다(Docs/Design/BuildTargets 3.5절 BS3b).
    private IReadOnlyList<string> UnusedPublicDependencies()
    {
        var seenByCheck = new Dictionary<string, HashSet<string>>(StringComparer.OrdinalIgnoreCase);
        foreach (NativeAction action in actions)
        {
            if (action.Kind == "Compile" && ViewOf(action) is not null && modules[action.Module].PublicHeaderCheckOf is string checkedModule)
            {
                if (!seenByCheck.TryGetValue(checkedModule, out HashSet<string>? seen))
                {
                    seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                    seenByCheck[checkedModule] = seen;
                }

                seen.UnionWith(Checked(action).Seen);
            }
        }

        bool Reflective(NativeModuleInput module) => module.Metadata.Count != 0 || module.ReflectionSources.Count != 0;
        bool ReachesReflection(string name) =>
            LinkClosure.Reachable([name], modules).Any(reached => modules.TryGetValue(reached, out NativeModuleInput? value) && Reflective(value));
        var unused = new List<string>();
        foreach ((string checkedName, HashSet<string> seenModules) in seenByCheck.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            if (!modules.TryGetValue(checkedName, out NativeModuleInput? checkedModule))
            {
                continue;
            }

            string[] idle = [.. checkedModule.PublicDependencies.Where(name => modules.TryGetValue(name, out NativeModuleInput? dependency) &&
                    !dependency.ThirdParty && dependency.ModuleDirectory is not null && !seenModules.Contains(dependency.Name) &&
                    (Reflective(checkedModule) || !ReachesReflection(dependency.Name)))
                .Order(StringComparer.Ordinal)];
            if (idle.Length != 0)
            {
                unused.Add(checkedModule.Name + ": " + string.Join(", ", idle));
            }
        }

        return unused.Count == 0 ? [] : ["Unused public dependencies (no public header includes them): " + string.Join("; ", unused)];
    }

    /// <summary>문구에 쓰는 루트 기준 경로(루트 밖이면 그대로)다.</summary>
    public string Display(string path) =>
        DirectoryPath.IsAtOrUnder(path, request.RootDirectory) ? Path.GetRelativePath(request.RootDirectory, path).Replace('\\', '/') : path;

    // 경로 → 소유 모듈·영역이다(한 빌드 안에서 캐시한다).
    internal sealed class OwnerMap
    {
        private readonly string root;
        private readonly string output;
        private readonly string generated;
        // 폴더·디렉터리는 끝 구분자를 붙여 정규화해 두고 접두 비교한다(경로마다 GetFullPath를 다시 하지 않는다).
        private readonly List<(string Directory, NativeModuleInput[] Modules)> folders;
        private readonly List<(string Directory, string Module)> outsidePublic = [];
        private readonly Dictionary<string, string[]> publicDirectories = new(StringComparer.OrdinalIgnoreCase);
        private readonly IReadOnlyDictionary<string, NativeModuleInput> modules;
        private readonly ConcurrentDictionary<string, Owner?> cache = new(NativeToolchains.PathComparer);

        public OwnerMap(NativeBuildRequest request, IReadOnlyDictionary<string, NativeModuleInput> modules)
        {
            this.modules = modules;
            root = Path.TrimEndingDirectorySeparator(DirectoryPath.Full(request.RootDirectory));
            output = Path.TrimEndingDirectorySeparator(DirectoryPath.Full(request.OutputDirectory));
            generated = Path.Combine(output, "Generated");
            folders = [.. modules.Values.Where(module => module.ModuleDirectory is not null)
                .GroupBy(module => Path.TrimEndingDirectorySeparator(DirectoryPath.Full(module.ModuleDirectory!, root)), NativeToolchains.PathComparer)
                .Select(group => (group.Key, group.OrderBy(module => module.Name, StringComparer.Ordinal).ToArray()))
                .OrderByDescending(item => item.Key.Length)];
            foreach (NativeModuleInput module in modules.Values)
            {
                publicDirectories[module.Name] = [.. module.PublicIncludeDirectories.Select(value => Prefix(DirectoryPath.Full(value, root)))];
            }

            folders = [.. folders.Select(folder => (Prefix(folder.Directory), folder.Modules))];
            // 모듈 폴더 밖에 있는 public include 디렉터리(쓰지 않는 공개 의존 판정에서 그 모듈이 쓴 것으로 센다).
            foreach (NativeModuleInput module in modules.Values.Where(module => !module.ThirdParty && module.ModuleDirectory is not null))
            {
                string own = Prefix(DirectoryPath.Full(module.ModuleDirectory!, root));
                foreach (string directory in publicDirectories[module.Name].Where(directory => !directory.StartsWith(own, DirectoryPath.Comparison)))
                {
                    outsidePublic.Add((directory, module.Name));
                }
            }
        }

        // 끝 구분자를 붙인 정규 경로다(접두 비교가 경로 성분 경계를 지킨다).
        private static string Prefix(string directory) => Path.TrimEndingDirectorySeparator(directory) + Path.DirectorySeparatorChar;

        private static bool Under(string normalized, string prefix) =>
            normalized.StartsWith(prefix, DirectoryPath.Comparison) || normalized.Length + 1 == prefix.Length && prefix.StartsWith(normalized, DirectoryPath.Comparison);

        // 경로를 담는, 모듈 폴더 밖 public include 디렉터리의 모듈이다.
        public IEnumerable<string> PublicOwnersOutsideFolders(string path)
        {
            string normalized = DirectoryPath.Full(path);
            return outsidePublic.Where(item => Under(normalized, item.Directory)).Select(item => item.Module);
        }

        // 모듈의 include 허가 폴더다: 그 모듈의 public·private include 디렉터리 가운데 다른 모듈 폴더 안(그 폴더 자신 포함)에 있는 것.
        // 모듈 폴더 밖의 넓은 디렉터리(시험 실행 파일의 Core/Source/Runtime 같은 루트 include)는 허가가 아니다.
        public IReadOnlyList<string> GrantsOf(NativeModuleInput module)
        {
            string? own = module.ModuleDirectory is null ? null : DirectoryPath.Full(module.ModuleDirectory, root);
            return [.. module.PublicIncludeDirectories.Concat(module.PrivateIncludeDirectories).Select(value => DirectoryPath.Full(value, root))
                .Where(directory => (own is null || !DirectoryPath.IsAtOrUnder(directory, own)) &&
                    folders.Any(folder => Under(DirectoryPath.Full(directory), folder.Directory)))];
        }

        public Owner? Of(string path) => cache.GetOrAdd(path, Find);

        private Owner? Find(string path)
        {
            // 출력 폴더는 메타 생성 폴더(<out>/Generated/<M>/Public·Private)만 소유가 있다.
            if (DirectoryPath.IsAtOrUnder(path, output))
            {
                if (!DirectoryPath.IsAtOrUnder(path, generated))
                {
                    return null;
                }

                string[] parts = Path.GetRelativePath(generated, path).Split(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                if (parts.Length < 3 || !modules.TryGetValue(parts[0], out NativeModuleInput? owner))
                {
                    return null;
                }

                return parts[1] switch
                {
                    "Public" => new([owner.Name], Area.Public),
                    "Private" => new([owner.Name], Area.Private),
                    _ => null
                };
            }

            if (!DirectoryPath.IsAtOrUnder(path, root))
            {
                return null;
            }

            string normalized = DirectoryPath.Full(path);
            foreach ((string directory, NativeModuleInput[] owners) in folders)
            {
                if (!Under(normalized, directory))
                {
                    continue;
                }

                string[] names = [.. owners.Select(module => module.Name)];
                if (owners.Any(module => publicDirectories[module.Name].Any(value => Under(normalized, value))))
                {
                    return new(names, Area.Public);
                }

                return new(names, Under(normalized, directory + "Tests" + Path.DirectorySeparatorChar) ? Area.Tests : Area.Private);
            }

            return null;
        }
    }

    // 한 소스(또는 PCH)에 보이는 모듈과 영역이다.
    internal sealed class Visibility
    {
        // 세 영역이 모두 보이는 모듈, 공개·시험 영역이 보이는 모듈, 공개 영역만 보이는 모듈, include 허가 폴더다.
        private readonly HashSet<string> all = new(StringComparer.OrdinalIgnoreCase);
        private readonly List<string> grants = [];
        private readonly HashSet<string> publicAndTests = new(StringComparer.OrdinalIgnoreCase);
        private readonly HashSet<string> publicOnly = new(StringComparer.OrdinalIgnoreCase);

        public bool Allows(Owner owner) => owner.Modules.Any(module => all.Contains(module) || publicAndTests.Contains(module) && owner.Area != Area.Private ||
            publicOnly.Contains(module) && owner.Area == Area.Public);

        public bool Grants(string path) => grants.Any(directory => DirectoryPath.IsAtOrUnder(path, directory));

        public static Visibility OfModule(NativeModuleInput module, IReadOnlyDictionary<string, NativeModuleInput> modules, OwnerMap owners)
        {
            var visibility = new Visibility();
            visibility.all.Add(module.Name);
            visibility.grants.AddRange(owners.GrantsOf(module));
            visibility.publicOnly.UnionWith(ModuleVisibility.Of(module, modules).Select(value => value.Name));
            return visibility;
        }

        public static Visibility OfGroup(NativeModuleInput host, SourceGroup group, IReadOnlyDictionary<string, NativeModuleInput> modules,
            OwnerMap owners)
        {
            var visibility = new Visibility();
            visibility.all.Add(host.Name);
            visibility.all.Add(group.Target);
            visibility.all.UnionWith(group.InternalModules);
            if (modules.TryGetValue(group.Target, out NativeModuleInput? target))
            {
                visibility.publicAndTests.UnionWith(ModuleVisibility.Of(target, modules).Select(value => value.Name));
                visibility.grants.AddRange(owners.GrantsOf(target));
            }

            foreach (string extra in group.Modules)
            {
                visibility.publicAndTests.Add(extra);
                visibility.publicOnly.UnionWith(ModuleVisibility.PublicClosure(extra, modules));
            }

            return visibility;
        }

        public static Visibility OfPublicEnvironment(NativeModuleInput provider, IReadOnlyDictionary<string, NativeModuleInput> modules)
        {
            var visibility = new Visibility();
            visibility.all.Add(provider.Name);
            visibility.publicOnly.UnionWith(ModuleVisibility.PublicClosure(provider.Name, modules));
            return visibility;
        }
    }
}
