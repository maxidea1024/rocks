using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

/// <summary>
/// 앞단(지금 clang 앞단, 새 리플렉션 헤더 파서 앞단)이 규칙 검증(<see cref="SchemaValidator"/>) 전에 만든 모델을 비교 가능한 JSON으로 쓴다
/// (Docs/Design/ReflectionHeaderParser.ko.md HP2·HP5 — 두 앞단 결과가 같은지 대조하는 자료). 키 순서·목록 순서는 결정적이다(타입은 이름 순, 멤버는 선언 순).
/// 경로는 정규 경로로 쓴다. 사용 예: <c>FrontEndModelDump.Write(path, options, declared)</c>.
/// </summary>
internal static class FrontEndModelDump
{
    /// <summary>덤프 형식 판이다.</summary>
    public const int Format = 1;

    private static readonly JsonSerializerOptions SpecOptions = new() { WriteIndented = false };

    /// <summary><c>--frontend-dump</c>가 있으면 <c>&lt;디렉터리&gt;/&lt;모듈&gt;.&lt;frontEnd&gt;.json</c>에 덤프를 쓴다.</summary>
    public static void WriteIfRequested(string frontEnd, CompilerOptions options, IReadOnlyDictionary<string, ClassModel> declared)
    {
        if (options.FrontEndDump is not string directory)
        {
            return;
        }

        Directory.CreateDirectory(directory);
        Write(Path.Combine(directory, options.Module + "." + frontEnd + ".json"), options.Module, options.Inputs, options.Imports, options.IdentityManifest, declared);
    }

    /// <summary>덤프를 path에 쓴다(UTF-8, LF).</summary>
    public static void Write(string path, string module, IReadOnlyList<ModuleInput> inputs, IReadOnlyList<string> imports, string? identityManifest,
        IReadOnlyDictionary<string, ClassModel> declared)
    {
        var root = new JsonObject
        {
            ["format"] = Format,
            ["module"] = module,
            ["inputs"] = new JsonArray([.. inputs.Select(input => (JsonNode)new JsonObject
            {
                ["path"] = Normalize(input.Path),
                ["include"] = input.Include,
                ["private"] = input.Private
            })]),
            ["imports"] = new JsonArray([.. imports.Select(item => (JsonNode)JsonValue.Create(Normalize(item))!)]),
            ["manifest"] = identityManifest is null ? null : Normalize(identityManifest),
            ["types"] = new JsonArray([.. declared.Values.OrderBy(type => type.Name, StringComparer.Ordinal).Select(Type)])
        };
        string text = root.ToJsonString(new JsonSerializerOptions { WriteIndented = true }).Replace("\r\n", "\n", StringComparison.Ordinal) + "\n";
        AtomicFile.WriteIfChanged(path, new UTF8Encoding(false).GetBytes(text));
    }

    private static JsonNode Type(ClassModel type) => new JsonObject
    {
        ["name"] = type.Name,
        ["id"] = type.Id,
        ["site"] = Site(type.Site),
        ["kind"] = type.IsEnum ? "enum" : type.IsStruct ? "struct" : "class",
        ["version"] = type.Version,
        ["base"] = type.Base,
        ["abstract"] = type.Abstract,
        ["final"] = type.Final,
        ["exported"] = type.Exported,
        ["worldOnly"] = type.WorldOnly,
        ["transient"] = type.Transient,
        ["deprecated"] = type.Deprecated,
        ["editorOnly"] = type.EditorOnly,
        ["noDefaultRoot"] = type.NoDefaultRoot,
        ["atomic"] = type.Atomic,
        ["netInput"] = type.NetInput,
        ["within"] = type.WithinSpelling,
        ["withinResolved"] = type.WithinResolved,
        ["subobjectClasses"] = new JsonArray([.. type.SubobjectClassSpellings.Select((entry, index) => (JsonNode?)JsonValue.Create(
            $"{entry.Field}={entry.Spelling}=>{(index < type.SubobjectClassResolved.Count ? type.SubobjectClassResolved[index] : "")}"))]),
        ["subobjectList"] = type.SubobjectListSpelling,
        ["subobjectRoot"] = type.SubobjectRootSpelling,
        ["subobjectAttach"] = type.SubobjectAttachSpelling,
        ["settings"] = type.SettingsBranch + "|" + type.SettingsSection,
        ["toolName"] = type.ToolName,
        ["bindsSpelling"] = type.BindsSpelling,
        ["binds"] = type.Binds,
        ["bindsSite"] = Site(type.BindsSite),
        ["header"] = type.Header,
        ["private"] = type.Private,
        ["underlying"] = type.Underlying,
        ["flagsEnum"] = type.FlagsEnum,
        ["toolPrefix"] = type.ToolPrefix,
        ["script"] = JsonSerializer.Serialize(type.Script, SpecOptions),
        ["editor"] = JsonSerializer.Serialize(type.Editor, SpecOptions),
        ["structBases"] = new JsonArray([.. type.StructBaseSpellings.Select(item => (JsonNode)JsonValue.Create(item)!)]),
        ["generatedBody"] = type.HasGeneratedBody,
        ["migrate"] = Site(type.HasMigrate ? type.MigrateSite : null),
        ["validate"] = Site(type.HasValidate ? type.ValidateSite : null),
        ["initSubobjectDefaults"] = Site(type.HasInitSubobjectDefaults ? type.InitSubobjectDefaultsSite : null),
        ["enumerators"] = new JsonArray([.. type.Enumerators.Select(item => (JsonNode)new JsonObject
        {
            ["name"] = item.Name,
            ["toolName"] = item.ToolName,
            ["displayName"] = item.DisplayName,
            ["help"] = item.Help,
            ["value"] = item.Value,
            ["hidden"] = item.Hidden
        })]),
        ["fields"] = new JsonArray([.. type.OwnFields.Select(Field)]),
        ["natives"] = new JsonArray([.. type.NativeMembers.Select(native => (JsonNode)new JsonObject
        {
            ["name"] = native.Name,
            ["site"] = Site(native.Site),
            ["spelling"] = native.Spelling,
            ["element"] = native.ElementSpelling,
            ["bitfield"] = native.Bitfield
        })]),
        ["worldOnlyNatives"] = new JsonArray([.. type.WorldOnlyNatives.Select(item => (JsonNode)new JsonObject
        {
            ["symbol"] = item.Symbol,
            ["path"] = item.Path,
            ["site"] = Site(item.Site)
        })]),
        ["functions"] = new JsonArray([.. type.Functions.Select(function => (JsonNode)new JsonObject
        {
            ["id"] = function.Id,
            ["site"] = Site(function.Site),
            ["name"] = function.Name,
            ["spec"] = JsonSerializer.Serialize(function.Spec, SpecOptions),
            ["static"] = function.IsStatic,
            ["const"] = function.IsConst,
            ["virtual"] = function.IsVirtual,
            ["pureVirtual"] = function.IsPureVirtual,
            ["finalFunction"] = function.IsFinal,
            ["parameters"] = new JsonArray([.. function.Parameters.Select(Field)]),
            ["result"] = function.Result is null ? null : Field(function.Result),
            ["returnsResult"] = function.ReturnsResult
        })]),
        ["unreflectedFunctions"] = new JsonArray([.. type.UnreflectedFunctions.Select(item => (JsonNode)new JsonObject
        {
            ["name"] = item.Name,
            ["site"] = Site(item.Site),
            ["override"] = item.Override,
            ["final"] = item.Final
        })]),
        ["accessors"] = new JsonArray([.. type.Accessors.Select(item => (JsonNode)new JsonObject
        {
            ["name"] = item.Name,
            ["field"] = item.Field,
            ["setter"] = item.Setter,
            ["site"] = Site(item.Site)
        })]),
        ["rpcSenders"] = new JsonArray([.. type.RpcSenders.Select(item => (JsonNode)new JsonObject
        {
            ["name"] = item.Name,
            ["rpc"] = item.Rpc,
            ["site"] = Site(item.Site)
        })])
    };

    private static JsonNode Field(FieldModel field) => new JsonObject
    {
        ["id"] = field.Id,
        ["site"] = Site(field.Site),
        ["name"] = field.Name,
        ["spelling"] = field.NativeSpelling,
        ["canonical"] = field.CanonicalSpelling,
        ["bitfield"] = field.Bitfield,
        ["spec"] = JsonSerializer.Serialize(field.Spec, SpecOptions)
    };

    private static JsonNode? Site(SourceSite? site) => site is null ? null : new JsonObject { ["file"] = Normalize(site.File), ["line"] = site.Line };

    private static string Normalize(string path) => PathProbe.IsFile(path) ? CanonicalPath.Resolve(path) : Path.GetFullPath(path);
}
