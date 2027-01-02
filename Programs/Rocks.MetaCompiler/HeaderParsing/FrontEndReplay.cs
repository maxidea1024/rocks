using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

/// <summary>
/// 진단 명령 <c>frontend-replay &lt;clang 앞단 덤프&gt; &lt;출력 덤프&gt;</c>다(Docs/Design/ReflectionHeaderParser.ko.md HP2c). clang 앞단 덤프에 담긴 모듈 입력·import·
/// identity 명세로 새 앞단(<see cref="HeaderFrontEnd"/>)만 다시 돌려 같은 형식의 덤프를 쓴다(clang 실행 없음 — 두 덤프를 비교해 차이를 좁힌다). import
/// descriptor가 빌드 뒤 지워진 stage 경로면 같은 이름의 게시본(<c>&lt;out&gt;/Metadata/</c>)을 쓴다.
/// </summary>
internal static class FrontEndReplay
{
    /// <summary>명령을 실행한다. 새 앞단이 진단을 내면 그 진단을 출력하고 1이다.</summary>
    public static int Run(string[] arguments)
    {
        if (arguments.Length != 2)
        {
            Console.Error.WriteLine("usage: frontend-replay <clang dump> <output dump>");
            return 2;
        }

        JsonElement root = JsonDocument.Parse(File.ReadAllText(arguments[0])).RootElement;
        string module = root.GetProperty("module").GetString()!;
        List<ModuleInput> inputs = [.. root.GetProperty("inputs").EnumerateArray().Select(input =>
            new ModuleInput(input.GetProperty("path").GetString()!, input.GetProperty("include").GetString()!, input.GetProperty("private").GetBoolean()))];
        List<string> imports = [.. root.GetProperty("imports").EnumerateArray().Select(item => Published(item.GetString()!))];
        string? manifestPath = root.GetProperty("manifest").ValueKind == JsonValueKind.String ? root.GetProperty("manifest").GetString() : null;
        StableIdManifest? manifest = manifestPath is null ? null : StableIdManifest.Load(manifestPath);
        Dictionary<string, ClassModel> imported = CompilerDriver.LoadImports(imports, module).Types;
        try
        {
            Dictionary<string, ClassModel> declared = HeaderFrontEnd.Build(inputs, manifest, imported, module, requireGeneratedBody: true,
                CoreKeywordTable.DataModel.Llp64);
            FrontEndModelDump.Write(arguments[1], module, inputs, imports, manifestPath, declared);
            return 0;
        }
        catch (MetadataException error)
        {
            SourceSite site = error.Site ?? new(inputs[0].Path, 1);
            Console.Error.WriteLine($"{site.File}:{site.Line}: error {error.Code}: {error.Message}");
            return 1;
        }
    }

    // <out>/.metadata-stage/<tag>/<Module>.rocksmeta.json → <out>/Metadata/<Module>.rocksmeta.json(stage가 지워졌을 때).
    private static string Published(string path)
    {
        if (PathProbe.IsFile(path))
        {
            return path;
        }

        string? stage = Path.GetDirectoryName(Path.GetDirectoryName(path));
        string? output = stage is null ? null : Path.GetDirectoryName(stage);
        return output is null ? path : Path.Combine(output, "Metadata", Path.GetFileName(path));
    }
}
