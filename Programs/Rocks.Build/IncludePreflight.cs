using System.Collections.Concurrent;
using Rocks.Tooling.Common;

namespace Rocks.Build;

/// <summary>
/// 컴파일 전에 하는 include 소유 검사다(Docs/Design/BuildTargets 3.5절 BS1c). 계획의 컴파일·PCH 액션에서 시작해 <c>#include</c>를 그 액션의
/// include 폴더로 따라가며 <see cref="IncludeOwnership"/>과 같은 규칙으로 본다. 전처리 조건 안의 include는 켜지는지 모르므로 따라가지 않는다 —
/// 그래서 여기서 나온 위반은 컴파일 뒤의 기록 검사에서도 위반이고, 놓친 것은 기록 검사가 잡는다. 사용 예:
/// <code>
/// IReadOnlyList&lt;IncludeOwnership.Violation&gt; found = new IncludePreflight(request, plan.Actions, ownership, inputs).Run();
/// </code>
/// </summary>
internal sealed class IncludePreflight(NativeBuildRequest request, IReadOnlyList<NativeAction> actions, IncludeOwnership ownership, BuildInputs inputs)
{
    private readonly SourceTreeSnapshot tree = new();
    private readonly string root = DirectoryPath.Full(request.RootDirectory);
    private readonly ConcurrentDictionary<string, Lazy<IncludeDirective[]>> directives = new(NativeToolchains.PathComparer);
    // include 폴더 목록이 같은 액션은 철자 풀이를 함께 쓴다(시험 실행 파일의 모든 소스 묶음이 한 목록이다).
    private readonly ConcurrentDictionary<string, IncludeResolver> resolvers = new(StringComparer.Ordinal);
    private readonly ConcurrentDictionary<string, bool> followed = new(NativeToolchains.PathComparer);

    /// <summary>
    /// 위반을 계획의 액션 순서로 돌려준다. (보는 쪽, 헤더)마다 하나이고 문구에 실제 소스와 include 사슬이 있다. <paramref name="selected"/>를
    /// 주면 참인 액션만 본다(증분 빌드가 다시 컴파일할 것).
    /// </summary>
    public IReadOnlyList<IncludeOwnership.Violation> Run(Func<NativeAction, bool>? selected = null, CancellationToken cancellationToken = default)
    {
        var byId = actions.ToDictionary(action => action.Id, StringComparer.Ordinal);
        var groups = new Dictionary<string, (IncludeOwnership.View View, List<NativeAction> Actions)>(StringComparer.OrdinalIgnoreCase);
        var order = new List<string>();
        foreach (NativeAction action in actions)
        {
            if (ownership.ViewOf(action) is not { } view || (selected is not null && !selected(action)))
            {
                continue;
            }

            if (!groups.TryGetValue(view.Key, out var group))
            {
                group = (view, []);
                groups.Add(view.Key, group);
                order.Add(view.Key);
            }

            group.Actions.Add(action);
        }

        var pchClosures = new ConcurrentDictionary<string, Lazy<HashSet<string>>>(StringComparer.Ordinal);
        HashSet<string> PchClosure(NativeAction pch) => pchClosures.GetOrAdd(pch.Id, _ => new(() => Closure(pch, cancellationToken))).Value;
        var found = new IReadOnlyList<IncludeOwnership.Violation>[order.Count];
        Parallel.For(0, order.Count, new ParallelOptions { MaxDegreeOfParallelism = request.MaxParallelism, CancellationToken = cancellationToken }, index =>
        {
            (IncludeOwnership.View view, List<NativeAction> members) = groups[order[index]];
            var excluded = new HashSet<string>(NativeToolchains.PathComparer);
            foreach (string id in members.SelectMany(action => action.Dependencies).Distinct(StringComparer.Ordinal))
            {
                if (byId.TryGetValue(id, out NativeAction? pch) && pch.Kind == "Pch")
                {
                    excluded.UnionWith(PchClosure(pch));
                }
            }

            found[index] = Scan(view, members, excluded, cancellationToken);
        });
        return [.. found.SelectMany(value => value)];
    }

    // 보임이 같은 소스들에서 닿는 헤더를 너비 우선으로 본다. 헤더마다 처음 닿은(가장 짧은) 사슬을 적는다.
    private List<IncludeOwnership.Violation> Scan(IncludeOwnership.View view, List<NativeAction> members, HashSet<string> excluded,
        CancellationToken cancellationToken)
    {
        var violations = new List<IncludeOwnership.Violation>();
        var parents = new Dictionary<string, string?>(NativeToolchains.PathComparer);
        var pending = new Queue<(string Path, IncludeResolver Resolver)>();
        foreach (NativeAction action in members)
        {
            IncludeResolver resolver = ResolverOf(action);
            foreach (string source in action.SourceMembers.Select(DirectoryPath.Full))
            {
                if (parents.TryAdd(source, null))
                {
                    pending.Enqueue((source, resolver));
                }
            }
        }

        // 지금 대기 중인 파일까지는 나란히 읽어 둔 것이다. 너비 우선이라 다 쓰면 다음 단계가 모두 대기 중이다.
        int read = 0;
        while (pending.Count != 0)
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (read == 0)
            {
                read = pending.Count;
                ReadAhead([.. pending.Select(item => item.Path)]);
            }

            --read;
            (string Path, IncludeResolver Resolver) current = pending.Dequeue();
            foreach (IncludeDirective include in DirectivesOf(current.Path))
            {
                if (include.Conditional || current.Resolver.Find(include, current.Path) is not string path || parents.ContainsKey(path) || !Followed(path) ||
                    excluded.Contains(path) || FoundBesideIncluder(include, current.Path, parents))
                {
                    continue;
                }

                parents.Add(path, current.Path);
                if (ownership.Judge(view, path) is not { } owner)
                {
                    pending.Enqueue((path, current.Resolver));
                    continue;
                }

                var chain = new List<string>();
                string source = current.Path;
                while (parents[source] is string parent)
                {
                    chain.Add(ownership.Display(source));
                    source = parent;
                }

                chain.Reverse();
                violations.Add(ownership.Describe(ownership.Display(source), path, owner, view, chain));
            }
        }

        return violations;
    }

    // clang-cl은 따옴표 include를 그 파일의 폴더 다음에 그 파일을 include한 파일들의 폴더에서도 찾는다(MSVC 호환). 그 폴더에 같은 철자의
    // 파일이 있으면 어느 파일이 열리는지 여기서 정할 수 없으므로 넘어간다(기록 검사가 본다).
    private bool FoundBesideIncluder(IncludeDirective include, string file, Dictionary<string, string?> parents)
    {
        if (!include.Quoted || IncludeResolver.Beside(tree, include, file) is not null)
        {
            return false;
        }

        for (string? includer = parents[file]; includer is not null; includer = parents[includer])
        {
            if (IncludeResolver.Beside(tree, include, includer) is not null)
            {
                return true;
            }
        }

        return false;
    }

    // PCH 헤더에서 닿는 모든 경로다(PCH 헤더 포함). 기록 검사가 빼는 경로를 위반으로 말하지 않게 조건 안의 include까지 넉넉히 넣고, 지난
    // 빌드의 PCH 기록이 있으면 그 경로도 더한다(매크로 include처럼 철자로 알 수 없는 것).
    private HashSet<string> Closure(NativeAction pch, CancellationToken cancellationToken)
    {
        IncludeResolver resolver = ResolverOf(pch);
        var closure = new HashSet<string>(NativeToolchains.PathComparer);
        var pending = new List<string>();
        foreach (string header in pch.SourceMembers.Select(DirectoryPath.Full))
        {
            closure.Add(header);
            pending.Add(header);
        }

        foreach (DependencyEntry entry in DependencyRecord.Read(pch.DependencyRecord!) ?? [])
        {
            if (closure.Add(entry.Path))
            {
                pending.Add(entry.Path);
            }
        }

        while (pending.Count != 0)
        {
            cancellationToken.ThrowIfCancellationRequested();
            ReadAhead(pending);
            var next = new List<string>();
            foreach (string current in pending)
            {
                foreach (IncludeDirective include in DirectivesOf(current))
                {
                    if (resolver.Find(include, current) is string path && !closure.Contains(path) && Followed(path))
                    {
                        closure.Add(path);
                        next.Add(path);
                    }
                }
            }

            pending = next;
        }

        return closure;
    }

    // 의존 기록에 들고 소유가 있을 수 있는 경로인가(Executor가 기록에서 빼는 것과 같은 조건 + 저장소 안).
    private bool Followed(string path) => followed.GetOrAdd(path, key =>
        DirectoryPath.IsAtOrUnder(key, root) && !inputs.IsToolchainOwned(key) && !inputs.IsProduced(key));

    // 파일을 하나씩 열며 기다리지 않게 나란히 읽어 둔다.
    private void ReadAhead(IReadOnlyList<string> paths) => ParallelReads.For(paths.Count, index => DirectivesOf(paths[index]));

    private IncludeDirective[] DirectivesOf(string path) => directives.GetOrAdd(path, static key => new(() =>
    {
        try
        {
            return IncludeDirectives.Read(File.ReadAllText(key));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // 읽을 수 없는 파일은 컴파일러가 알린다.
            return [];
        }
    })).Value;

    // 컴파일러가 받는 include 폴더를 액션 인자에서 순서대로 읽는다.
    private IncludeResolver ResolverOf(NativeAction action)
    {
        string prefix = request.Toolchain.Platform == NativePlatform.Windows ? "/I" : "-I";
        string[] directories = [.. action.Arguments.Where(argument => argument.Length > prefix.Length && argument.StartsWith(prefix, StringComparison.Ordinal))
            .Select(argument => DirectoryPath.Full(argument[prefix.Length..], root)).Distinct(NativeToolchains.PathComparer)];
        return resolvers.GetOrAdd(string.Join('\n', directories), _ => new IncludeResolver(directories, tree));
    }
}
