using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

/// <summary>도구 DLL이 지금 소스로 만든 것인지 보는 검사(<see cref="SourceFreshness"/>)의 시험이다.</summary>
internal static class SourceFreshnessTests
{
    // 시험에 쓰는 프로젝트다. 이 시험 프로그램 옆에 DLL과 PDB가 늘 있다.
    private const string Project = "Rocks.Tooling.Common";

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("SourceFreshness.FindsChangedRemovedAndNewSources", () => Check(options.Root));
        suite.Add("SourceFreshness.ReportsAMissingPdb", CheckMissingPdb);
    }

    private static void Check(string root)
    {
        using var temporary = new TemporaryDirectory();
        string source = Path.GetFullPath(Path.Combine(root, "Programs", Project));
        string copy = Path.Combine(temporary.Root, "Programs", Project);
        foreach (string file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
        {
            string target = Path.Combine(copy, Path.GetRelativePath(source, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
        }

        string binaries = Path.Combine(temporary.Root, "bin-under-test");
        Directory.CreateDirectory(binaries);
        foreach (string extension in new[] { ".dll", ".pdb" })
        {
            File.Copy(Path.Combine(AppContext.BaseDirectory, Project + extension), Path.Combine(binaries, Project + extension));
        }

        string Relocate(string path) => Path.GetFullPath(path).StartsWith(source + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
            ? Path.Combine(copy, Path.GetRelativePath(source, path))
            : path;
        IReadOnlyList<string> Differences() => SourceFreshness.Differences(binaries, Relocate);

        Verify.Equal("", string.Join("; ", Differences()), "The sources the DLL was built from");

        // 시각만 바뀐 파일은 같은 소스다.
        string changed = Path.Combine(copy, "SourceFreshness.cs");
        File.SetLastWriteTimeUtc(changed, DateTime.UtcNow.AddDays(1));
        Verify.Equal("", string.Join("; ", Differences()), "A source whose time changed but not its content");

        File.AppendAllText(changed, "\n");
        string removed = Path.Combine(copy, "AtomicFile.cs");
        File.Delete(removed);
        string added = Path.Combine(copy, "Nested", "Added.cs");
        Directory.CreateDirectory(Path.GetDirectoryName(added)!);
        File.WriteAllText(added, "// new\n");
        Directory.CreateDirectory(Path.Combine(copy, "obj"));
        File.WriteAllText(Path.Combine(copy, "obj", "Generated.cs"), "// not a source\n");
        Verify.Equal(string.Join("; ", new[] { changed + ": changed", removed + ": removed", added + ": new" }.Order(StringComparer.Ordinal)),
            string.Join("; ", Differences().Order(StringComparer.Ordinal)), "Changed, removed and new sources");
    }

    private static void CheckMissingPdb()
    {
        using var temporary = new TemporaryDirectory();
        File.Copy(Path.Combine(AppContext.BaseDirectory, Project + ".dll"), Path.Combine(temporary.Root, Project + ".dll"));
        string message = SourceFreshness.StaleMessage(temporary.Root, "Programs/Rocks.ToolTests") ?? "";
        Verify.That(message.Contains(Project + ".dll: no PDB file", StringComparison.Ordinal) &&
            message.Contains("dotnet build Programs/Rocks.ToolTests", StringComparison.Ordinal), "missing PDB message: " + message);
    }
}
