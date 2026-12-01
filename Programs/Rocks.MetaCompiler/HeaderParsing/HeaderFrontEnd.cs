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

    private readonly Dictionary<string, string> identifiers = new(StringComparer.Ordinal);

    private readonly Dictionary<string, ClassModel> classes = new(StringComparer.Ordinal);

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
        foreach (ModuleInput input in inputs)
        {
            foreach (ParsedType type in ReflectionHeaderParser.Parse(input.Path, File.ReadAllText(input.Path)))
            {
                parsed.Add((input, type));
            }
        }

        // 알려진 이름: 이 모듈과 import의 리플렉션 타입, Binds 실제 타입(템플릿이면 이름).
        var knownTypes = new HashSet<string>(StringComparer.Ordinal);
        var knownTemplates = new HashSet<string>(StringComparer.Ordinal);
        void AddBinds(string binds)
        {
            string spelling = Normalize(binds);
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

        var frontEnd = new HeaderFrontEnd(manifest, imported, module, requireGeneratedBody, new TypeSpellingResolver(knownTypes, knownTemplates, dataModel));
        foreach ((ModuleInput input, ParsedType type) in parsed)
        {
            SourceSite site = new(type.File, type.Line);
            try
            {
                if (type.Kind == ParsedTypeKind.Enum)
                {
                    frontEnd.BuildEnum(input, type);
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
            if (!parsed.Any(item => item.Input.Path == file))
            {
                ModuleInput input = inputs.First(candidate => candidate.Path == file);
                throw new MetadataException($"reflected header declares no ROCKS_CLASS, ROCKS_STRUCT or ROCKS_ENUM: {input.Include}", "RMC2000",
                    "The build found ROCKS_CLASS/ROCKS_STRUCT/ROCKS_ENUM markup in this header (a markup line inside #if 0 or a disabled branch still counts); " +
                    "remove the markup line or make the declaration compile.").At(new(input.Path, 1));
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

    // 완전 한정 철자(Binds·Within)의 정규형: 앞 '::'와 토큰 사이 공백 규칙을 clang 출력처럼 맞춘다.
    private static string Normalize(string spelling) => spelling.Trim().TrimStart(':').Replace(" ", "", StringComparison.Ordinal)
        .Replace(",", ", ", StringComparison.Ordinal);
}
