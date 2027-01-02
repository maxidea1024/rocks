using System.Collections.Concurrent;

namespace Rocks.Build;

/// <summary>
/// 모듈이 늘거나 줄었을 때 그 변화가 번역 단위의 결과를 바꿀 수 있는지 본다(Docs/Design/BuildReuse 11장). key에서는 정의 헤더의 다른 모듈 API 매크로 줄과
/// include 디렉터리 인자를 빼고(<see cref="Key"/>), 그 대신 그 번역 단위가 쓰는 매크로의 값과 파일을 찾은 디렉터리의 순서를 견준다. 새 디렉터리의 파일이 먼저
/// 열릴 수 있는지는 <see cref="IncludeCheck"/>가 지금 인자로 본다. 빌드 하나 동안만 쓰고, 여러 스레드가 함께 불러도 된다. 사용 예:
/// <code>
/// ModuleState? state = modules.Capture(action, opened, includes);          // 컴파일한 뒤
/// string? changed = modules.Difference(action, opened, includes, state);    // 다음 빌드. null이면 그대로다
/// </code>
/// </summary>
internal sealed class ModuleCheck(NativeModuleReuse mode, Func<string, string> readText)
{
    private const string Define = "#define ";

    private readonly ConcurrentDictionary<string, Lazy<Definitions?>> definitions = new(IncludeInventory.Names);

    private readonly ConcurrentDictionary<string, Lazy<ApiMacroUse>> uses = new(IncludeInventory.Names);

    // 정의 헤더 하나다: 다른 모듈의 API 매크로와, 그 줄을 뺀 나머지.
    private sealed record Definitions(string Rest, IReadOnlyDictionary<string, string> Macros);

    public NativeModuleReuse Mode { get; } = mode;

    public ModuleReuseReport Report { get; } = new();

    /// <summary>이 판정을 쓰는 액션인가다. PCH는 아니다: 그 key가 PCH의 정체라 무엇이든 다르면 다른 PCH다.</summary>
    public bool Covers(NativeAction action) => action.Kind == "Compile" && IncludeCheck.Applies(action) && (action.Definitions is null || DefinitionsOf(action) is not null);

    /// <summary>이 액션이 강제 include하는 정의 헤더인가다. 내용은 <see cref="Key"/>와 <see cref="ModuleState.Macros"/>가 대신하므로 의존 해시로 견주지 않는다.</summary>
    public static bool IsDefinitions(NativeAction action, string path) => action.Definitions is string header && IncludeInventory.Names.Equals(header, path);

    /// <summary>정의 헤더에서 다른 모듈의 API 매크로 줄을 뺀 내용이다. 정의 헤더가 없으면 빈 글이다.</summary>
    public string Rest(NativeAction action) => action.Definitions is null ? "" : DefinitionsOf(action)!.Rest;

    /// <summary>include 디렉터리 인자를 뺀 인자다.</summary>
    public static IEnumerable<string> OtherArguments(IReadOnlyList<string> arguments)
    {
        for (int index = 0; index < arguments.Count; ++index)
        {
            if (arguments[index] is "-I" or "/I")
            {
                ++index;
            }
            else if (!IsInclude(arguments[index]))
            {
                yield return arguments[index];
            }
        }
    }

    /// <summary>다른 모듈의 API 매크로 줄과 include 디렉터리를 뺀 선언 입력 key다.</summary>
    public string Key(NativeAction action, string toolchain, BuildInputs inputs)
    {
        var tokens = new List<string> { "module-reuse 1", toolchain, action.Id, action.Tool };
        foreach (string input in action.Inputs)
        {
            tokens.Add(input);
            tokens.Add(IsDefinitions(action, input) ? Rest(action) : inputs.Content(input));
        }

        tokens.Add("declared-inputs");
        foreach (string declared in action.DeclaredInputs.Distinct(NativeToolchains.PathComparer))
        {
            tokens.Add(declared);
            tokens.Add(inputs.Declared(declared));
        }

        tokens.Add("identity");
        tokens.AddRange(action.Identity);
        tokens.Add("arguments");
        tokens.AddRange(OtherArguments(action.Arguments));
        return Fingerprints.Strings(tokens);
    }

    /// <summary>파일의 글을 이미 읽은 쪽이 알려 준다. 다시 읽지 않는다.</summary>
    public void Remember(string path, string text) => uses.TryAdd(path, new(ApiMacroUse.Read(text)));

    /// <summary>지금의 상태다. <paramref name="opened"/>는 컴파일러가 연 파일(생성 헤더 포함)이고 <paramref name="includes"/>는 같은 때의 include 상태다.</summary>
    /// <exception cref="IOException">파일을 읽지 못한다.</exception>
    public ModuleState Capture(NativeAction action, IReadOnlyList<string> opened, IncludeState includes)
    {
        var names = new SortedSet<string>(StringComparer.Ordinal);
        var pieces = new SortedSet<string>(StringComparer.Ordinal);
        void Add(ApiMacroUse use)
        {
            names.UnionWith(use.Names);
            pieces.UnionWith(use.Pieces);
        }

        foreach (string path in opened.Where(path => !IsDefinitions(action, path)))
        {
            Add(uses.GetOrAdd(path, key => new(() => ApiMacroUse.Read(readText(key)), LazyThreadSafetyMode.PublicationOnly)).Value);
        }

        // 매크로의 값도 다른 매크로의 이름이나 조각일 수 있다.
        Add(ApiMacroUse.Read(Rest(action)));
        foreach (string argument in action.Arguments.Where(argument => argument.StartsWith("/D", StringComparison.Ordinal) || argument.StartsWith("-D", StringComparison.Ordinal)))
        {
            Add(ApiMacroUse.Read(argument[2..]));
        }

        IReadOnlyDictionary<string, string> defined = MacrosOf(action);
        names.UnionWith(defined.Keys.Where(name => pieces.Any(piece => ApiMacroUse.CanMake(piece, name))));
        return new(new SortedDictionary<string, string?>(names.ToDictionary(name => name, name => defined.GetValueOrDefault(name)), StringComparer.Ordinal), [.. pieces],
            Folders(action, opened, includes));
    }

    /// <summary>기록할 때와 달라져 다시 컴파일해야 하는 첫 이유다. 없으면 null이다. 연 파일의 내용은 이미 확인된 것이어야 한다.</summary>
    public string? Difference(NativeAction action, IReadOnlyList<string> opened, IncludeState includes, ModuleState recorded)
    {
        IReadOnlyDictionary<string, string> defined = MacrosOf(action);
        foreach ((string name, string? value) in recorded.Macros)
        {
            if (defined.GetValueOrDefault(name) != value)
            {
                return $"{name} changed";
            }
        }

        if (recorded.Pieces.Count != 0 && defined.Keys.FirstOrDefault(name => !recorded.Macros.ContainsKey(name) &&
            recorded.Pieces.Any(piece => ApiMacroUse.CanMake(piece, name))) is string made)
        {
            return $"{made} is new and can be made by joining names";
        }

        return Folders(action, opened, includes).SequenceEqual(recorded.Folders, StringComparer.Ordinal) ? null : "the include directories that its files come from changed";
    }

    private static bool IsInclude(string argument) => argument.StartsWith("-I", StringComparison.Ordinal) || argument.StartsWith("/I", StringComparison.Ordinal);

    private IReadOnlyDictionary<string, string> MacrosOf(NativeAction action) => action.Definitions is null ? new Dictionary<string, string>() : DefinitionsOf(action)!.Macros;

    private Definitions? DefinitionsOf(NativeAction action) =>
        definitions.GetOrAdd(action.Definitions!, path => new(() => Parse(readText(path), LinkTypes.ApiMacro(action.Module)), LazyThreadSafetyMode.PublicationOnly)).Value;

    // 빌드가 쓰는 형식(ModuleDefinitions.Content)만 안다. 줄이 이어지거나 주석이 열리면 한 줄이 다음 줄의 뜻을 바꾸므로 가르지 않는다.
    private static Definitions? Parse(string text, string own)
    {
        var macros = new Dictionary<string, string>(StringComparer.Ordinal);
        var rest = new System.Text.StringBuilder();
        foreach (string line in text.Split('\n'))
        {
            if (line.TrimEnd().EndsWith('\\') || line.Contains("/*", StringComparison.Ordinal))
            {
                return null;
            }

            int end = line.StartsWith(Define, StringComparison.Ordinal) ? line.IndexOf(' ', Define.Length) : -1;
            string name = end < 0 ? "" : line[Define.Length..end];
            if (name != own && LinkTypes.IsApiMacro(name))
            {
                macros[name] = line[(end + 1)..];
            }
            else
            {
                rest.Append(line).Append('\n');
            }
        }

        return new(rest.ToString(), macros);
    }

    // 결과에 영향을 줄 수 있는 include 디렉터리다. 철자 맨 앞의 ..로 디렉터리 밖의 파일을 열 수 있으므로, 그 단계 수만큼의 상위 폴더로도 본다.
    private static string[] Folders(NativeAction action, IReadOnlyList<string> opened, IncludeState includes)
    {
        var holding = new HashSet<string>(IncludeInventory.Names);
        foreach (string path in opened.Concat(includes.Rivals).Concat(includes.Asked.Values.SelectMany(found => found)))
        {
            for (string? folder = IncludeInventory.Parent(path); folder is not null && holding.Add(folder); folder = IncludeInventory.Parent(folder))
            {
            }
        }

        var folders = new List<string>();
        var seen = new HashSet<string>(IncludeInventory.Names);
        for (int index = 0; index < action.Arguments.Count; ++index)
        {
            string argument = action.Arguments[index];
            string? spelling = argument is "-I" or "/I" ? index + 1 < action.Arguments.Count ? action.Arguments[++index] : null : IsInclude(argument) ? argument[2..] : null;
            if (spelling is null || !seen.Add(IncludeInventory.Trim(spelling)))
            {
                continue;
            }

            // 이름 목록으로 보는 번역 단위는 찾는 자리를 철자로 알 수 없다. 모든 디렉터리의 순서를 본다.
            string? place = IncludeInventory.Trim(spelling);
            bool relevant = includes.Names is not null;
            for (int step = 0; step <= includes.ParentSteps && place is not null && !relevant; ++step, place = IncludeInventory.Parent(place))
            {
                relevant = holding.Contains(place);
            }

            if (relevant)
            {
                folders.Add(spelling);
            }
        }

        return [.. folders];
    }
}
