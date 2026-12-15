using System.Numerics;
using System.Text.RegularExpressions;

namespace Rocks.MetaCompiler;

/// <summary>
/// 새 앞단(UHT식 — Docs/Design/ReflectionHeaderParser.ko.md HP2c)이다. 모듈 리플렉션 헤더를 <see cref="ReflectionHeaderParser"/>로 읽어 clang 앞단이 규칙 검증
/// (<see cref="SchemaValidator"/>) 전에 만들던 것과 같은 모델(<see cref="ClassModel"/> 사전)을 짓는다. 규칙·진단(RMC 코드·문구·위치)은 clang 앞단
/// (<c>ClangAstParser.Visit</c>·<c>VisitEnum</c>·<c>ParseFunctions</c>·<c>ParseAccessors</c>)과 같다. 형식 철자는 <see cref="TypeSpellingResolver"/>,
/// 열거자 값·배열 크기는 <see cref="IntegerConstantEvaluator"/>가 정한다.
/// 사용 예: <c>Dictionary&lt;string, ClassModel&gt; declared = HeaderFrontEnd.Build(options.Inputs, manifest, imported, options.Module, true, dataModel);</c>
/// </summary>
internal sealed partial class HeaderFrontEnd
{
    private const string ReflectedSelfMarker = "rocksReflectedSelf";

    private static readonly string[] UnsignedBitfieldSpellings = ["unsigned char", "unsigned short", "unsigned int", "unsigned long long", "unsigned long"];

    private readonly StableIdManifest? manifest;

    private readonly IReadOnlyDictionary<string, ClassModel> imported;

    private readonly string module;

    private readonly bool requireGeneratedBody;

    private readonly TypeSpellingResolver resolver;

    private TypeSpellingResolver? baseResolver;

    private readonly Dictionary<string, string> identifiers = new(StringComparer.Ordinal);

    private readonly Dictionary<string, ClassModel> classes = new(StringComparer.Ordinal);

    // 이 모듈 리플렉션 타입의 종류다(NATIVE raw pointer 대상 판정 — 6.4절).
    private readonly Dictionary<string, ParsedTypeKind> moduleKinds = new(StringComparer.Ordinal);

    // 이 모듈의 리플렉션 상수(한정 이름 → 값 — 6.2절)다.
    private readonly Dictionary<string, BigInteger> constants = new(StringComparer.Ordinal);

    private HeaderFrontEnd(StableIdManifest? manifest, IReadOnlyDictionary<string, ClassModel> imported, string module, bool requireGeneratedBody,
        TypeSpellingResolver resolver)
    {
        this.manifest = manifest;
        this.imported = imported;
        this.module = module;
        this.requireGeneratedBody = requireGeneratedBody;
        this.resolver = resolver;
    }

    [GeneratedRegex(@"^[A-Za-z_][A-Za-z0-9_]*\z", RegexOptions.CultureInvariant)]
    private static partial Regex AsciiIdentifier();

    /// <summary>모듈 입력 헤더의 리플렉션 선언으로 모델을 짓는다.</summary>
    /// <exception cref="MetadataException">파서·해석·규칙 위반(clang 앞단과 같은 RMC 코드).</exception>
    public static Dictionary<string, ClassModel> Build(IReadOnlyList<ModuleInput> inputs, StableIdManifest? manifest,
        IReadOnlyDictionary<string, ClassModel> imported, string module, bool requireGeneratedBody, CoreKeywordTable.DataModel dataModel)
    {
        var parsed = new List<(ModuleInput Input, ParsedType Type)>();
        var parsedConstants = new List<ParsedConstant>();
        var constantHeaders = new HashSet<string>(StringComparer.Ordinal);
        var plainRecords = new HashSet<string>(StringComparer.Ordinal);
        var plainTemplates = new HashSet<string>(StringComparer.Ordinal);
        var usingDeclarations = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (ModuleInput input in inputs)
        {
            ParsedHeader header = ReflectionHeaderParser.ParseAll(input.Path, File.ReadAllText(input.Path));
            foreach (ParsedType type in header.Types)
            {
                parsed.Add((input, type));
            }

            parsedConstants.AddRange(header.Constants);
            if (header.Constants.Count != 0)
            {
                constantHeaders.Add(input.Path);
            }

            plainRecords.UnionWith(header.PlainRecords);
            plainTemplates.UnionWith(header.PlainTemplates);
            // 모듈 리플렉션 헤더의 using 선언을 합친다. 같은 이름이 다른 대상을 가리키면 어느 쪽인지 정할 수 없으므로 오류다.
            foreach ((string name, string target) in header.UsingDeclarations)
            {
                if (usingDeclarations.TryGetValue(name, out string? earlier) && earlier != target)
                {
                    throw new MetadataException($"using declaration {name} names {target} here but {earlier} in another reflected header of the module", "RMC2001",
                        "Give the using declarations of one name the same target in every reflected header of the module, or qualify the type.").At(new(input.Path, 1));
                }

                usingDeclarations[name] = target;
            }
        }

        // 알려진 이름: 이 모듈과 import의 리플렉션 타입, Binds 실제 타입(템플릿이면 이름).
        var knownTypes = new HashSet<string>(StringComparer.Ordinal);
        var knownTemplates = new HashSet<string>(StringComparer.Ordinal);
        void AddBinds(string binds)
        {
            string spelling = NormalizeSpelling(binds);
            int open = spelling.IndexOf('<', StringComparison.Ordinal);
            if (open > 0)
            {
                knownTemplates.Add(spelling[..open]);
            }
            else if (spelling.Length != 0)
            {
                knownTypes.Add(spelling);
            }
        }

        foreach ((ModuleInput _, ParsedType type) in parsed)
        {
            knownTypes.Add(type.QualifiedName);
            if (type.Kind == ParsedTypeKind.Struct && Specifiers.Struct(type.Arguments, type.QualifiedName).Binds is { Length: > 0 } binds)
            {
                AddBinds(binds);
            }

            if (type.Kind == ParsedTypeKind.Enum && Specifiers.Enum(type.Arguments, type.QualifiedName).Binds is { Length: > 0 } enumBinds)
            {
                AddBinds(enumBinds);
            }
        }

        foreach (ClassModel type in imported.Values)
        {
            knownTypes.Add(type.Name);
            AddBinds(type.Binds);
        }

        var frontEnd = new HeaderFrontEnd(manifest, imported, module, requireGeneratedBody, new TypeSpellingResolver(knownTypes, knownTemplates, dataModel, usingDeclarations))
        {
            // struct base 해석은 같은 리플렉션 헤더의 비리플렉션 레코드·템플릿도 본다(비리플렉션 빈 base — 2.3절, 생성 IsEmptyV 검사가 대조한다).
            baseResolver = new TypeSpellingResolver(new HashSet<string>(knownTypes.Concat(plainRecords), StringComparer.Ordinal),
                new HashSet<string>(knownTemplates.Concat(plainTemplates), StringComparer.Ordinal), dataModel, usingDeclarations)
        };
        foreach (ParsedConstant constant in parsedConstants)
        {
            frontEnd.BuildConstant(constant);
        }

        foreach ((ModuleInput _, ParsedType type) in parsed)
        {
            frontEnd.moduleKinds[type.QualifiedName] = type.Kind;
        }

        foreach ((ModuleInput input, ParsedType type) in parsed)
        {
            SourceSite site = new(type.File, type.Line);
            try
            {
                if (type.Kind == ParsedTypeKind.Enum)
                {
                    frontEnd.BuildEnum(input, type);
                }
                else if (type.Kind == ParsedTypeKind.Interface)
                {
                    frontEnd.BuildInterface(input, type);
                }
                else
                {
                    frontEnd.BuildRecord(input, type);
                }
            }
            catch (MetadataException error) when (error.Site is null)
            {
                throw error.At(site);
            }
        }

        foreach ((ModuleInput input, ParsedType type) in parsed)
        {
            if (input.Path.Length != 0 && type.Outer is not null && type.OuterAccess != "public")
            {
                string noun = type.Kind == ParsedTypeKind.Enum ? "enum" : type.Kind == ParsedTypeKind.Struct ? "struct" : "class";
                throw type.Kind == ParsedTypeKind.Enum
                    ? new MetadataException($"{type.QualifiedName}: a reflected enum nested in a class must be public", "RMC2401",
                        "Declare the nested ROCKS_ENUM in a public section or move it to namespace scope.").At(new SourceSite(type.File, type.Line))
                    : new MetadataException($"{type.QualifiedName}: a reflected {noun} nested in a class must be public",
                        hint: $"Declare the nested {(type.Kind == ParsedTypeKind.Struct ? "ROCKS_STRUCT" : "ROCKS_CLASS")} type in a public section or move it to namespace scope.")
                        .At(new SourceSite(type.File, type.Line));
            }
        }

        foreach (string file in inputs.Select(input => input.Path))
        {
            // 리플렉션 상수만 둔 헤더(6.2절)도 리플렉션 헤더다.
            if (!parsed.Any(item => item.Input.Path == file) && !constantHeaders.Contains(file))
            {
                ModuleInput input = inputs.First(candidate => candidate.Path == file);
                throw new MetadataException($"reflected header declares no ROCKS_CLASS, ROCKS_STRUCT, ROCKS_ENUM, ROCKS_INTERFACE or ROCKS_CONSTANT: {input.Include}", "RMC2000",
                    "The build found ROCKS_CLASS/ROCKS_STRUCT/ROCKS_ENUM/ROCKS_CONSTANT markup in this header (a markup line inside #if 0 or a disabled branch " +
                    "still counts); remove the markup line or make the declaration compile.").At(new(input.Path, 1));
            }
        }

        if (frontEnd.classes.Count == 0)
        {
            throw new MetadataException("no ROCKS_CLASS, ROCKS_STRUCT or ROCKS_ENUM definitions found in the module's reflected headers");
        }

        return frontEnd.classes;
    }

    // 찾기 범위: 자기 → base(리플렉션 클래스·struct) → 바깥(한정 이름 접두) → 전역.
    private static List<string> Scopes(string qualified, IEnumerable<string> bases)
    {
        var scopes = new List<string> { qualified };
        scopes.AddRange(bases.Where(item => item.Length != 0));
        for (string prefix = qualified; prefix.Contains("::", StringComparison.Ordinal);)
        {
            prefix = prefix[..prefix.LastIndexOf("::", StringComparison.Ordinal)];
            scopes.Add(prefix);
        }

        scopes.Add("");
        return scopes;
    }

    // 리플렉션 상수 하나를 평가해 등록한다(6.2절): 형식은 정수 키워드, 식은 정수 상수식(앞 상수를 그 namespace 범위로 찾는다), 값은 형식 범위 안.
    private void BuildConstant(ParsedConstant constant)
    {
        SourceSite site = new(constant.File, constant.Line);
        const string Form = "Write 'ROCKS_CONSTANT inline constexpr <integer type> Name = <integer constant expression>;' (Docs/Design/ReflectionHeaderParser.ko.md section 6.2).";
        List<string> scopes = Scopes(constant.QualifiedName, []);
        scopes.RemoveAt(0);
        if (!resolver.TryResolve(constant.TypeTokens, scopes, out string type, out _) ||
            !IntegerConstantEvaluator.TryGetRange(type, out BigInteger min, out BigInteger max) || type == "bool")
        {
            throw new MetadataException($"{constant.QualifiedName}: a ROCKS_CONSTANT must have an integer type", "RMC2307", Form).At(site);
        }

        if (!IntegerConstantEvaluator.TryEvaluate(constant.Initializer, new Dictionary<string, BigInteger>(), ResolveForConstant, out BigInteger value,
            out string? error, name => FindConstant(name, scopes)))
        {
            throw new MetadataException($"{constant.QualifiedName}: ROCKS_CONSTANT value is not an integer constant expression the metadata compiler can evaluate ({error})",
                "RMC2307", Form).At(site);
        }

        if (value < min || value > max)
        {
            throw new MetadataException($"{constant.QualifiedName}: ROCKS_CONSTANT value {value} is outside its type {type}", "RMC2307", Form).At(site);
        }

        if (!constants.TryAdd(constant.QualifiedName, value))
        {
            throw new MetadataException($"{constant.QualifiedName}: ROCKS_CONSTANT declared twice", "RMC2307", "Declare each reflected constant once.").At(site);
        }
    }

    // 리플렉션 상수 이름 찾기: 범위 순서대로 '범위::이름'을 보고 처음 찾은 것이다(앞 '::'면 전역만 — 5절 이름 찾기와 같은 순서).
    private BigInteger? FindConstant(string name, IReadOnlyList<string> scopes)
    {
        if (name.StartsWith("::", StringComparison.Ordinal))
        {
            return constants.TryGetValue(name[2..], out BigInteger global) ? global : null;
        }

        foreach (string scope in scopes)
        {
            if (constants.TryGetValue(scope.Length == 0 ? name : scope + "::" + name, out BigInteger value))
            {
                return value;
            }
        }

        return null;
    }

    // ROCKS_STRUCT base: 리플렉션 타입이거나 같은 리플렉션 헤더의 비리플렉션 레코드(빈 base — 2.3절)다.
    private string ResolveStructBase(IReadOnlyList<CppToken> tokens, IReadOnlyList<string> scopes, string symbol)
    {
        if (resolver.TryResolve(tokens, scopes, out string spelling, out _) || baseResolver!.TryResolve(tokens, scopes, out spelling, out _))
        {
            return spelling;
        }

        return Resolve(tokens, scopes, symbol);
    }

    private string Resolve(IReadOnlyList<CppToken> tokens, IReadOnlyList<string> scopes, string symbol)
    {
        if (!resolver.TryResolve(tokens, scopes, out string spelling, out string? error))
        {
            throw new MetadataException($"{symbol}: {error}", "RMC2001",
                "Use a Core keyword type, a reflected type or a Core template (Docs/Design/ReflectionHeaderParser.ko.md section 5); declare other types as ROCKS_NATIVE members.");
        }

        return spelling;
    }

    private string Identity(string kind, string symbol)
    {
        if (manifest is null)
        {
            throw new MetadataException($"{symbol}: stable identity requires an identity manifest", "RMC2100",
                "Pass --identity-manifest and register this declaration with the identity authoring tool.");
        }

        string id;
        try
        {
            id = manifest.Resolve(kind, symbol);
        }
        catch (InvalidDataException error)
        {
            throw new MetadataException($"{symbol}: stable identity unavailable: {error.Message}", "RMC2100",
                "Use the identity authoring tool to register or explicitly rename the declaration; ordinary builds never modify the manifest.");
        }

        if (!identifiers.TryAdd(id, symbol))
        {
            throw new MetadataException($"{symbol}: duplicate stable ID already used by {identifiers[id]}");
        }

        return id;
    }

    // 완전 한정 철자(Binds·Within·SubobjectClass)의 정규형: 앞 '::'와 토큰 사이 공백 규칙을 clang 출력처럼 맞춘다.
    internal static string NormalizeSpelling(string spelling) => spelling.Trim().TrimStart(':').Replace(" ", "", StringComparison.Ordinal)
        .Replace(",", ", ", StringComparison.Ordinal);
}
