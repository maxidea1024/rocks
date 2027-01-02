using System.Reflection.Metadata;
using System.Security.Cryptography;

namespace Rocks.Tooling.Common;

/// <summary>
/// 도구 DLL이 지금 소스로 만든 것인지 본다. 시험 프로그램이 시작할 때 부른다. 옛 DLL로 돈 시험은 고친 코드를 하나도 보지 않고 통과하기 때문이다.
/// 컴파일러가 PDB에 적은 소스 파일의 SHA-256을 지금 파일과 견주므로 파일 시각에 기대지 않는다. 사용 예:
/// <code>
/// if (SourceFreshness.StaleMessage(AppContext.BaseDirectory, "Programs/Rocks.Build.Tests") is { } stale)
/// {
///     Console.Error.WriteLine(stale);
///     return 2;
/// }
/// </code>
/// </summary>
public static class SourceFreshness
{
    // 문장에 적는 파일 수의 한도다.
    private const int ShownDifferences = 5;

    // Programs/Directory.Build.props의 PathMap이 저장소 루트 대신 적는 철자다. 도구는 어느 작업 사본에서 지어도 같은 파일이어야 한다.
    private const string MappedRoot = "/_/";

    // PDB 문서의 해시 알고리즘 표시 가운데 SHA-256이다(Portable PDB 규격).
    private static readonly Guid Sha256 = new("8829d00f-11b8-4213-878b-770e8597ac16");

    /// <summary>
    /// directory의 Rocks DLL이 지금 소스와 다르면 무엇이 다르고 어떻게 다시 빌드하는지를 말하는 영어 문장이다. 같으면 null이다. project는 다시
    /// 빌드할 프로젝트(저장소 기준 경로)다.
    /// </summary>
    public static string? StaleMessage(string directory, string project)
    {
        IReadOnlyList<string> differences = Differences(directory);
        if (differences.Count == 0)
        {
            return null;
        }

        string more = differences.Count > ShownDifferences ? $"{Environment.NewLine}  ... and {differences.Count - ShownDifferences} more" : "";
        return $"The DLLs in {directory} were not built from the current sources, so their results would not cover the current code:" +
            string.Concat(differences.Take(ShownDifferences).Select(difference => Environment.NewLine + "  " + difference)) + more +
            $"{Environment.NewLine}Build them first: dotnet build {project} -c Debug";
    }

    /// <summary>
    /// directory에 있는 <c>Rocks.*.dll</c>의 소스 가운데 지금 파일과 다른 것(내용이 바뀜, 없어짐, 새로 생김)과 PDB가 없는 DLL이다. 모두 같으면
    /// 비어 있다. relocate는 PDB에 적힌 경로를 실제로 읽을 경로로 바꾼다(시험용). null이면 그대로다.
    /// </summary>
    public static IReadOnlyList<string> Differences(string directory, Func<string, string>? relocate = null)
    {
        var differences = new List<string>();
        // 시험은 DLL을 다른 폴더에 베껴 놓는다. 그때는 도는 프로그램의 저장소를 본다.
        string? root = RepositoryRoot(directory) ?? RepositoryRoot(AppContext.BaseDirectory);
        string Resolve(string path)
        {
            string actual = root is not null && path.StartsWith(MappedRoot, StringComparison.Ordinal) ? Path.Combine(root, path[MappedRoot.Length..]) : path;
            return relocate is null ? actual : relocate(actual);
        }

        foreach (string assembly in Directory.EnumerateFiles(directory, "Rocks.*.dll").Order(StringComparer.Ordinal))
        {
            string symbols = Path.ChangeExtension(assembly, ".pdb");
            if (!File.Exists(symbols))
            {
                differences.Add($"{Path.GetFileName(assembly)}: no PDB file");
                continue;
            }

            Compare(symbols, Resolve, differences);
        }

        return differences;
    }

    private static void Compare(string symbols, Func<string, string> relocate, List<string> differences)
    {
        using FileStream stream = File.OpenRead(symbols);
        using MetadataReaderProvider provider = MetadataReaderProvider.FromPortablePdbStream(stream);
        MetadataReader reader = provider.GetMetadataReader();
        var compiled = new HashSet<string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        foreach (DocumentHandle handle in reader.Documents)
        {
            Document document = reader.GetDocument(handle);
            string path = Path.GetFullPath(relocate(reader.GetString(document.Name)));
            compiled.Add(path);
            // 빌드가 만드는 소스(전역 using, 어셈블리 정보)는 사람이 고치지 않는다.
            if (IsBuildOutput(path) || reader.GetGuid(document.HashAlgorithm) != Sha256)
            {
                continue;
            }

            if (!File.Exists(path))
            {
                differences.Add($"{path}: removed");
            }
            else if (!SHA256.HashData(File.ReadAllBytes(path)).AsSpan().SequenceEqual(reader.GetBlobBytes(document.Hash)))
            {
                differences.Add($"{path}: changed");
            }
        }

        // 새 파일: 프로젝트 폴더의 .cs는 모두 컴파일되므로(SDK의 기본 항목) PDB에 없으면 빌드한 뒤에 생긴 것이다.
        if (ProjectDirectory(compiled, Path.GetFileNameWithoutExtension(symbols)) is not { } project)
        {
            return;
        }

        foreach (string path in Directory.EnumerateFiles(project, "*.cs", SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            if (!compiled.Contains(path) && !IsBuildOutput(path))
            {
                differences.Add($"{path}: new");
            }
        }
    }

    private static string? RepositoryRoot(string directory)
    {
        for (string? current = Path.GetFullPath(directory); current is not null; current = Path.GetDirectoryName(current))
        {
            if (File.Exists(Path.Combine(current, "Programs", "Directory.Build.props")))
            {
                return current;
            }
        }

        return null;
    }

    // <어셈블리 이름>.csproj가 있는 폴더다. 컴파일한 소스의 상위 폴더에서 찾고, 없으면 null이다.
    private static string? ProjectDirectory(IEnumerable<string> sources, string assembly)
    {
        foreach (string source in sources.Where(source => !IsBuildOutput(source)))
        {
            for (string? directory = Path.GetDirectoryName(source); directory is not null; directory = Path.GetDirectoryName(directory))
            {
                if (File.Exists(Path.Combine(directory, assembly + ".csproj")))
                {
                    return directory;
                }
            }
        }

        return null;
    }

    private static bool IsBuildOutput(string path) => path.Split('/', '\\').Any(part => part is "obj" or "bin");
}
