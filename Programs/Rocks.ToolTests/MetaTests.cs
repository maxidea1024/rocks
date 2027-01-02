using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static partial class MetaTests
{
    // 시험 하나가 앞단을 고정하는 Probe 환경 key다(MetaCompilerArguments.FrontEndOverride).
    private const string FrontEndVariable = MetaCompilerArguments.FrontEndOverride;

    private const string Preamble = "#include <Meta/Annotations.h>\n#include <Object/ObjectRefs.h>\n#include <Object/Object.h>\n#include <Core/Text/String.h>\nnamespace probe {\n";

    // MetaCompiler·Clang probe 프로세스 하나의 제한이다. meta 시험은 여러 개가 함께 돌아, 바쁜 PC에서는 멀쩡한 probe도 기준 시간을 넘긴다. 일하는
    // 중이면 끊지 않는다(Docs/Design/UnityBuildPch.ko.md 13.1절). clang을 차례로 여러 번 띄우므로 CPU 시간의 합은 보지 않는다.
    internal static readonly ProcessTimeLimit ProbeTimeLimit = new(TimeSpan.FromMinutes(5), Idle: TimeSpan.FromMinutes(5), Maximum: TimeSpan.FromMinutes(30));

    private static string Declaration(string? field = null,
        string bases = "public rocks::Object", string extra = "") =>
        Preamble + $"ROCKS_CLASS()\nstruct Value : {bases} {{\n" +
        (field ?? "ROCKS_PROPERTY() rocks::int32 count = 0;") + "\n" + extra + "\n};\n}\n";

    // 공백을 모두 지운 텍스트다(clang-format 줄바꿈과 무관하게 생성 코드 조각을 찾는다).
    private static string Compact(string text) => Regex.Replace(text, @"\s+", "", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // 생성 소스에서 타입 하나의 구간이다: 그 타입의 위치 주석("// <헤더>:<줄> <타입>")부터 다음 타입의 위치 주석 앞까지다(필드 주석은
    // "<타입>::<필드>"라 구간을 끊지 않는다 — Docs/Design/ReflectionGeneratedSources.ko.md 5.4절).
    private static string SourceSection(string source, string type)
    {
        Regex marker = new(@"^// \S+:\d+ (?<symbol>[A-Za-z_][\w:]*)\r?$", RegexOptions.Multiline | RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);
        int start = -1;
        foreach (Match match in marker.Matches(source))
        {
            string symbol = match.Groups["symbol"].Value;
            if (start < 0)
            {
                if (symbol == type)
                {
                    start = match.Index;
                }

                continue;
            }

            if (!symbol.StartsWith(type + "::", StringComparison.Ordinal))
            {
                return source[start..match.Index];
            }
        }

        Verify.That(start >= 0, "generated source has no site comment for " + type);
        return source[start..];
    }

    // meta 시험 등록이 함께 쓰는 실행 문맥이다: 시험 묶음, 옵션, MetaCompiler·Clang 실행 환경(formatter 반영),
    // MetaCompiler 실행 파일, Clang 경로.
    private sealed record MetaContext(TestSuite Suite, Options Options, IReadOnlyDictionary<string, string?> Environment,
        string Generator, string Compiler);

    public static void Register(TestSuite suite, Options options, IReadOnlyDictionary<string, string?> environment)
    {
        string compiler = options.Required("compiler");
        string generator = Path.GetFullPath(options.Required("metacompiler"));
        // 묶음 앞단(--meta-frontend — Docs/Design/ReflectionHeaderParser.ko.md HP5). 모르는 값은 거부한다.
        MetaCompilerArguments.FrontEnd = options.Optional("meta-frontend") switch
        {
            null => null,
            "clang" => "clang",
            "header" => "header",
            string other => throw new ArgumentException($"--meta-frontend={other}: use clang or header")
        };
        if (!File.Exists(generator))
        {
            throw new FileNotFoundException("MetaCompiler executable missing", generator);
        }

        Dictionary<string, string?> actualEnvironment = new(environment, OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        if (options.Optional("formatter") is string formatter)
        {
            actualEnvironment["ROCKS_CLANG_FORMAT"] = formatter;
        }

        GeneratedBodyReviewTests.Register(suite, options, actualEnvironment);
        TypeConvenienceCompilerTests.Register(suite, options, actualEnvironment);
        NativeClassCompilerTests.Register(suite, options, actualEnvironment);
        NativeTypeKeyCompilerTests.Register(suite, options, actualEnvironment);
        IdentityCompilerTests.Register(suite, options, actualEnvironment);
        IdentityCliReviewTests.Register(suite, options, actualEnvironment);
        ModuleMetaTests.Register(suite, options, actualEnvironment);
        IdentityModuleCliTests.Register(suite, options, actualEnvironment);
        ValueKindTableTests.Register(suite, options, actualEnvironment);
        MetaContext context = new(suite, options, actualEnvironment, generator, compiler);
        RegisterCli(context);
        RegisterValueKinds(context);
        RegisterClassRefs(context);
        RegisterOptionals(context);
        RegisterMaps(context);
        RegisterObjectRefMaps(context);
        RegisterStaticArrays(context);
        RegisterReflectedConstants(context);
        RegisterServe(context);
        RegisterInstancedStructs(context);
        RegisterPropertyBags(context);
        RegisterStructInheritance(context);
        RegisterTextFields(context);
        RegisterBitfields(context);
        RegisterFieldFlags(context);
        RegisterPacked(context);
        RegisterEditorOnlyBlocks(context);
        RegisterHeaderTokenizer(context);
        RegisterHeaderParser(context);
        RegisterTypeSpelling(context);
        RegisterClassFlags(context);
        RegisterEditorMeta(context);
        RegisterStructs(context);
        RegisterShaderParameters(context);
        RegisterShaderParameterResources(context);
        RegisterValidateHooks(context);
        RegisterBinds(context);
        RegisterArrays(context);
        RegisterPathThunks(context);
        RegisterArrayRestrictions(context);
        RegisterNative(context);
        RegisterCanonicalTypes(context);
        RegisterSettings(context);
        RegisterLogFieldVisitors(context);
        RegisterRejectedCells(context);
        RegisterRejectedSpecifiers(context);
        RegisterSparksBinding(context);
        RegisterFunctions(context);
        RegisterEvents(context);
        RegisterSparksFunctions(context);
        RegisterSparksEvents(context);
        RegisterSparksComputed(context);
        RegisterScriptOverrides(context);
        RegisterInterfaces(context);
        RegisterNotify(context);
        RegisterNetSpecifiers(context);
        RegisterRpcs(context);
        RegisterBindUsage(context);
        RegisterCheats(context);
        RegisterEditorButtons(context);
        RegisterSetters(context);
        RegisterEditHooks(context);
        RegisterCookedLevelData(context);
        RegisterSubobjects(context);
        RegisterDependencyRecords(context);
    }

    // 거부 시험 하나(name)를 등록한다. sources의 원본마다 MetaCompiler가 code 진단(reason을 담은 문장)으로 거부해야 한다.
    // module은 생성할 모듈 이름이다(Binds 시험은 CoreTypeBindings).
    private static void AddRejectGroup(MetaContext context, string name, IEnumerable<string> sources, string code, string reason,
        string module = MetaCompilerArguments.Module)
    {
        string[] fixedSources = sources.ToArray();
        context.Suite.Add(name, async () =>
        {
            using Probe probe = new(context.Options, context.Environment, context.Generator, context.Compiler, module);
            foreach (string source in fixedSources)
            {
                await probe.RejectAsync(source, code, reason);
            }
        });
    }
}
