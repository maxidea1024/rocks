using Rocks.Build;
using Rocks.Build.Cli;
using Rocks.Tooling.Common;

/// <summary>바뀐 모듈만 두 앞단을 대조하는 값(<c>shadow:&lt;리비전&gt;</c>)과 그 모듈 고르기를 본다(Docs/Design/ReflectionHeaderParser.ko.md HP5c).</summary>
internal static class MetadataFrontEndTests
{
    public static async Task RunAsync(string root, Action<string> pass)
    {
        Check(MetadataFrontEnds.ShadowSince("shadow:origin/main") == "origin/main" && MetadataFrontEnds.Parse("shadow:origin/main") == MetadataFrontEnd.Shadow, "a revision");
        Check(MetadataFrontEnds.ShadowSince("shadow") is null && MetadataFrontEnds.ShadowSince(null) is null && MetadataFrontEnds.ShadowSince("header") is null, "no revision");
        await Rejects(() => Task.FromResult(MetadataFrontEnds.Parse("shadow:")), "shadow:<git revision>");

        string repository = Path.Combine(root, "changed modules 바뀐");
        string Write(string relative, string text)
        {
            string path = Path.Combine(repository, relative.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, text);
            return path;
        }

        async Task Git(params string[] arguments)
        {
            ProcessResult result = await ProcessRunner.RunAsync(new("git", ["-C", repository, "-c", "user.name=Rocks Build Tests", "-c", "user.email=tests@example.invalid",
                "-c", "commit.gpgsign=false", .. arguments], repository));
            Check(result.ExitCode == 0, "git " + string.Join(' ', arguments) + " failed: " + result.StdErr);
        }

        string[] names = ["Committed", "Manifest", "Edited", "Same", "Theirs", "Plain"];
        MetadataModule[] modules = [.. names.Select(name => new MetadataModule(name, Write($"{name}/ids.json", "{}\n"),
            [new(Write($"{name}/Public/{name}.h", "#pragma once\n"), name + ".h", false)], "", "", "", name + MetadataModule.DescriptorSuffix))];
        Write("Plain/Private/Plain.cpp", "int Plain();\n");
        await Git("init", "--quiet", "--initial-branch=base");
        await Git("add", ".");
        await Git("commit", "--quiet", "-m", "start");
        await Git("switch", "--quiet", "-c", "work");
        File.AppendAllText(modules[0].Headers[0].Path, "// committed\n");
        File.AppendAllText(modules[1].Manifest, "\n");
        File.AppendAllText(Path.Combine(repository, "Plain", "Private", "Plain.cpp"), "// not reflected\n");
        await Git("commit", "--quiet", "-a", "-m", "work");
        // 기준 쪽에만 있는 변경은 이 묶음의 것이 아니다.
        await Git("switch", "--quiet", "base");
        File.AppendAllText(modules[4].Headers[0].Path, "// theirs\n");
        await Git("commit", "--quiet", "-a", "-m", "theirs");
        await Git("switch", "--quiet", "work");
        File.AppendAllText(modules[2].Headers[0].Path, "// not committed\n");

        (string since, IReadOnlySet<string> changed) = await SourceWorkingSet.ChangedSinceAsync(repository, "base", null, CancellationToken.None);
        IReadOnlyList<string> selected = MetadataFrontEnds.ChangedModules(modules, changed);
        Check(since.Length >= 40 && selected.SequenceEqual(["Committed", "Manifest", "Edited"]), "changed modules: " + string.Join(", ", selected));
        Dictionary<string, string[]> uses = new() { ["Same"] = ["committed"], ["Theirs"] = ["Same"], ["Plain"] = [], ["Committed"] = ["Manifest"] };
        Check(MetadataFrontEnds.Dependents(modules, selected, name => uses.GetValueOrDefault(name, [])).SequenceEqual(["Same"]), "only the unchanged direct dependents");
        // 저장소의 아래 폴더에서 물어도 같은 경로다(git diff의 경로는 작업 사본 루트 기준이다).
        Check((await SourceWorkingSet.ChangedSinceAsync(Path.Combine(repository, "Plain"), "base", null, CancellationToken.None)).Files.SetEquals(changed), "asked from a folder inside");

        await Rejects(() => SourceWorkingSet.ChangedSinceAsync(repository, "no-such-revision", null, CancellationToken.None), "no-such-revision");
        await Rejects(() => SourceWorkingSet.ChangedSinceAsync(repository, "--all", null, CancellationToken.None), "not a git revision");
        // git의 객체 파일은 읽기 전용이라 시험 폴더를 지울 때 막힌다.
        foreach (string file in Directory.EnumerateFiles(Path.Combine(repository, ".git"), "*", SearchOption.AllDirectories))
        {
            File.SetAttributes(file, FileAttributes.Normal);
        }

        pass("metadata front ends: shadow:<revision> compares the modules whose reflected headers or manifest changed on this branch");
    }

    private static async Task Rejects<T>(Func<Task<T>> action, string expected)
    {
        try
        {
            await action();
        }
        catch (InvalidOperationException error) when (error.Message.Contains(expected, StringComparison.Ordinal))
        {
            return;
        }

        throw new InvalidOperationException("must be rejected with: " + expected);
    }

    private static void Check(bool condition, string detail)
    {
        if (!condition)
        {
            throw new InvalidOperationException("metadata front ends: " + detail);
        }
    }
}
