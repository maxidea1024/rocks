using Rocks.Build.Rules;

namespace Rocks.Build.Cli;

/// <summary>
/// C++ 함수 없이 실행 host가 정의하는 Sparks 선언 파일(<c>&lt;모듈&gt;.sparkbind.json5</c>)이다(Docs/Design/ScriptRuntime/53-EI12.ko.md 53.3절
/// a-D5). 사람이 모듈의 <c>Build.cs</c> 옆에 두고, 빌드는 내용을 해석하지 않고 타깃 출력의 <c>Metadata/</c>와 SDK의 <c>Sparks/Schema/</c>로 옮긴다
/// (형식 검사는 Sparks 컴파일러가 한다). 리플렉션이 없는 모듈도 가질 수 있다.
/// </summary>
/// <example><code>
/// HostBindingSchemas.Publish(context, modules);                    // &lt;출력&gt;/Metadata/ScriptWorld.sparkbind.json5
/// HostBindingSchemas.Stage(context.RootDirectory, module, folder); // SDK의 Sparks/Schema/ScriptWorld.sparkbind.json5
/// </code></example>
internal static class HostBindingSchemas
{
    /// <summary>선언 파일 이름의 끝이다.</summary>
    public const string Suffix = ".sparkbind.json5";

    /// <summary>모듈의 선언 파일이다. 모듈 폴더가 없거나 파일이 없으면 null이다.</summary>
    public static string? SourceOf(string root, NativeModuleInput module)
    {
        if (module.ModuleDirectory is not string directory)
        {
            return null;
        }

        string file = Path.GetFullPath(Path.Combine(root, directory, module.Name + Suffix));
        return File.Exists(file) ? file : null;
    }

    /// <summary>
    /// 타깃에 드는 모듈들의 선언 파일을 출력의 <c>Metadata/</c>에 맞춘다. 내용이 같으면 쓰지 않고(뒤 단계의 최신 판정을 지킨다), 이제 선언이 없는
    /// 모듈의 옛 파일은 지운다.
    /// </summary>
    public static void Publish(BuildContext context, IEnumerable<NativeModuleInput> modules)
    {
        string folder = Path.Combine(context.OutputDirectory, "Metadata");
        var published = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (NativeModuleInput module in modules)
        {
            if (SourceOf(context.RootDirectory, module) is not string source)
            {
                continue;
            }

            string name = module.Name + Suffix;
            published.Add(name);
            string target = Path.Combine(folder, name);
            byte[] bytes = File.ReadAllBytes(source);
            if (File.Exists(target) && File.ReadAllBytes(target).AsSpan().SequenceEqual(bytes))
            {
                continue;
            }

            Directory.CreateDirectory(folder);
            File.WriteAllBytes(target, bytes);
        }

        if (!Directory.Exists(folder))
        {
            return;
        }

        foreach (string existing in Directory.GetFiles(folder, "*" + Suffix))
        {
            if (!published.Contains(Path.GetFileName(existing)))
            {
                File.Delete(existing);
            }
        }
    }

    /// <summary>모듈의 선언 파일이 있으면 folder에 같은 이름으로 싣는다.</summary>
    public static void Stage(string root, NativeModuleInput module, string folder)
    {
        if (SourceOf(root, module) is not string source)
        {
            return;
        }

        Directory.CreateDirectory(folder);
        File.Copy(source, Path.Combine(folder, module.Name + Suffix));
    }
}
