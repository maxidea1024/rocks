using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// object가 작업 사본의 자리와 컴파일한 시각에 기대지 않는지 검사한다(Docs/Design/BuildReuse 3.4.1절, 5.1절 T2).
/// <list type="bullet">
/// <item>경로 접두 바꾸기: 긴 접두 우선, 비슷한 이름, 인자에 붙은 경로, 상대 경로.</item>
/// <item>이름이 긴 루트와 비 ASCII 루트에서 같은 소스를 짓는다: action Id, PCH 이름, object byte가 같다(단독·PCH 소비·묶음 번역 단위, Coverage를 뺀 모든 구성).</item>
/// <item><c>__FILE__</c> 철자, PDB의 소스 절대 경로, 진단의 절대 경로.</item>
/// </list>
/// </summary>
internal static class WorkspaceIndependenceTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        Prefixes(root);
        pass("workspace paths: longest prefix, separator boundary, argument spellings, relative paths");

        if (request.Toolchain.Platform != NativePlatform.Windows)
        {
            pass("workspace independent objects skipped (Windows clang-cl only)");
            return;
        }

        string near = Directory.CreateDirectory(Path.Combine(root, "wi")).FullName;
        string far = Directory.CreateDirectory(Path.Combine(root, "작업 사본 with a much longer directory name")).FullName;
        foreach (NativeConfiguration configuration in Enum.GetValues<NativeConfiguration>())
        {
            await SameObjectsAsync(request with { Configuration = configuration }, near, far);
        }

        pass("workspace independent objects: same action ids and PCH names in two roots for every configuration, same object bytes except Coverage");

        await SpellingsAsync(request, far);
        pass("workspace independent objects: __FILE__ spelling, absolute source paths in the PDB and in diagnostics");
    }

    private static void Prefixes(string root)
    {
        string work = Path.Combine(root, "rocks");
        string output = Path.Combine(work, "out", "debug");
        char separator = Path.DirectorySeparatorChar;
        var paths = new WorkspacePaths(work, output);
        void Expect(string text, string expected) =>
            Check(paths.Normalize(text) == expected, $"normalize {text}: {paths.Normalize(text)}, expected {expected}");

        Expect(work, "<R>");
        Expect(output, "<O>");
        Expect(work + separator + "a.cpp", "<R>" + separator + "a.cpp");
        Expect(output + separator + "a.cpp", "<O>" + separator + "a.cpp");
        Expect(output + "2" + separator + "a.cpp", "<R>" + separator + "out" + separator + "debug2" + separator + "a.cpp");
        Expect(work + "2" + separator + "a.cpp", work + "2" + separator + "a.cpp");
        Expect("-I" + work + separator + "inc", "-I<R>" + separator + "inc");
        Expect("-fmacro-prefix-map=" + output + separator + "=out", "-fmacro-prefix-map=<O>" + separator + "=out");
        Expect(work + ";" + output, "<R>;<O>");
        Expect("no path here", "no path here");
        if (OperatingSystem.IsWindows())
        {
            Expect("/I" + work + "\\inc", "/I<R>\\inc");
            Expect("/FI" + work.ToUpperInvariant().Replace('\\', '/') + "/x.h", "/FI<R>/x.h");
        }

        Check(paths.Key(Path.Combine(work, "a", "b.cpp")) == "<R>/a/b.cpp", "the key must use one separator: " + paths.Key(Path.Combine(work, "a", "b.cpp")));
        Check(paths.Relative(Path.Combine(work, "a", "b.cpp")) == Path.Combine("a", "b.cpp"), "a path below the root must become relative");
        Check(paths.Relative(work + "2") == work + "2" && paths.Relative(work) == work, "a path that is not below the root must stay absolute");
    }

    private static async Task SameObjectsAsync(NativeBuildRequest request, string near, string far)
    {
        (NativeBuildRequest first, NativeBuildRequest second) = (Fixture(request, near), Fixture(request, far));
        NativePlan firstPlan = ActionGraph.Create(first);
        NativePlan secondPlan = ActionGraph.Create(second);
        string name = request.Configuration.ToString();
        Check(firstPlan.Actions.Select(action => action.Id).SequenceEqual(secondPlan.Actions.Select(action => action.Id)),
            name + ": action ids depend on the root:\n" + string.Join("\n", firstPlan.Actions.Zip(secondPlan.Actions).Where(pair => pair.First.Id != pair.Second.Id)
                .Select(pair => pair.First.Id + " / " + pair.Second.Id)));
        // 시험이 세 모양을 모두 담는지 본다: 묶음이면서 PCH를 쓰는 것, PCH를 쓰지 않는 단독 번역 단위.
        NativeAction[] compiles = firstPlan.Actions.Where(action => action.Kind == "Compile").ToArray();
        Check(compiles.Any(action => action.Members is not null && action.Dependencies.Count != 0) &&
            compiles.Any(action => action.Members is null && action.Dependencies.Count == 0) &&
            compiles.Any(action => action.Members is null && action.Dependencies.Count != 0),
            name + ": the fixture must have a unity unit, a PCH consumer and a plain unit: " + string.Join(", ", compiles.Select(action =>
                Path.GetFileName(action.Source) + " members " + (action.Members?.Count ?? 0) + " after " + action.Dependencies.Count)));

        if (!ActionGraph.MakesWorkspaceIndependentObjects(request.Toolchain.Platform, request.Configuration))
        {
            return;
        }

        await BuildAsync(first);
        await BuildAsync(second);
        foreach (NativeAction action in compiles)
        {
            NativeAction other = secondPlan.Actions.Single(candidate => candidate.Id == action.Id);
            byte[] bytes = File.ReadAllBytes(action.Outputs[0]);
            Check(bytes.AsSpan().SequenceEqual(File.ReadAllBytes(other.Outputs[0])), $"{name}: the object of {action.Source} depends on the root");
            // 지금 내용이 같아도 루트가 든 object는 다른 루트에서 달라진다.
            Check(!Contains(bytes, first.RootDirectory), $"{name}: the object of {action.Source} contains the root path");
        }
    }

    private static async Task SpellingsAsync(NativeBuildRequest request, string folder)
    {
        NativeBuildRequest build = Fixture(request with { Configuration = NativeConfiguration.Debug }, folder);
        NativeBuildResult result = await BuildAsync(build);
        string executable = result.ModuleOutputs["WorkspaceApp"];
        ProcessResult run = await ProcessRunner.RunAsync(new(executable, [], build.RootDirectory, build.Toolchain.Environment));
        string[] expected = ["lib\\single.cpp", "lib\\Inline.h", "out\\Generated\\Made.h"];
        string[] printed = run.StdOut.Split('\n', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries);
        Check(run.ExitCode == 0 && printed.SequenceEqual(expected), "__FILE__ spellings: " + string.Join(", ", printed));

        // 디버거는 PDB의 절대 경로로 소스를 찾는다.
        byte[] symbols = File.ReadAllBytes(Path.ChangeExtension(executable, ".pdb"));
        Check(Contains(symbols, Path.Combine(build.RootDirectory, "lib", "single.cpp")), "the PDB must name sources by their absolute path");

        string broken = Path.Combine(build.RootDirectory, "lib", "single.cpp");
        string original = File.ReadAllText(broken);
        File.WriteAllText(broken, original + "int Broken() { return missing; }\n");
        NativeBuildResult failed = await new NativeBuildEngine().BuildAsync(build);
        File.WriteAllText(broken, original);
        Check(!failed.Succeeded && failed.Actions.Any(action => (action.StdOut + action.StdErr).Contains(broken + "(", StringComparison.OrdinalIgnoreCase)),
            "a diagnostic must name the source by its absolute path: " + string.Join("\n", failed.Actions.Select(action => action.StdOut + action.StdErr)));
    }

    // 소스 네 개의 작은 프로그램이다. one·two는 한 묶음이 되고 PCH를 쓴다. single은 묶음에서 빠진 PCH 소비자이고, defined는 첫 include 앞의
    // #define 때문에 둘 다 쓰지 않는다. 익명 namespace와 람다는 이름에 번역 단위 경로의 해시가 든다.
    internal static NativeBuildRequest Fixture(NativeBuildRequest request, string folder)
    {
        string Write(string relative, string text)
        {
            string path = Path.Combine(folder, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            if (!File.Exists(path) || File.ReadAllText(path) != text)
            {
                File.WriteAllText(path, text);
            }

            return path;
        }

        string output = Path.Combine(folder, "out", "preset");
        string made = Write(Path.Combine("out", "preset", "Generated", "Made.h"), "#pragma once\ninline const char* MadeFile() noexcept { return __FILE__; }\n");
        string header = Write(Path.Combine("lib", "Lib.h"), "#pragma once\n#include <stddef.h>\nstruct Shared { int value; double weight; };\n");
        Write(Path.Combine("lib", "Inline.h"), "#pragma once\n#include <Made.h>\ninline const char* InlineFile() noexcept { return __FILE__; }\n");
        static string Local(string name) => "namespace { struct Local { int value; }; }\nint " + name +
            "(int input) noexcept { Local local{input}; auto add = [local](int more) { return local.value + more; }; return add(1); }\n";
        string one = Write(Path.Combine("lib", "one.cpp"), "#include <Inline.h>\nint One(int input) noexcept { auto add = [input](int more) { return input + more; }; return add(1); }\n");
        string two = Write(Path.Combine("lib", "two.cpp"), Local("Two"));
        string single = Write(Path.Combine("lib", "single.cpp"), "#include <Inline.h>\n#include <stdio.h>\n" + Local("Single") +
            "void Print() noexcept { Shared shared{1, 2.0}; (void)shared; printf(\"%s\\n%s\\n%s\\n\", __FILE__, InlineFile(), MadeFile()); }\n");
        string defined = Write(Path.Combine("lib", "defined.cpp"), "#define WORKSPACE_FIXTURE 1\n#include <Inline.h>\n" + Local("Defined"));
        string main = Write(Path.Combine("app", "main.cpp"), "int One(int) noexcept;\nint Two(int) noexcept;\nint Single(int) noexcept;\nint Defined(int) noexcept;\n" +
            "void Print() noexcept;\nint main() { Print(); return One(1) + Two(1) + Single(1) + Defined(1) - 8; }\n");
        return request with
        {
            RootDirectory = folder,
            OutputDirectory = output,
            Modules =
            [
                new()
                {
                    Name = "WorkspaceLib",
                    Sources = [one, two, single, defined],
                    Unity = UnityMode.On,
                    UnityAnchorFiles = int.MaxValue,
                    UnityExclude = [single],
                    PublicIncludeDirectories = [Path.GetDirectoryName(header)!, Path.GetDirectoryName(made)!],
                    PrivatePchHeader = header
                },
                new() { Name = "WorkspaceApp", Kind = NativeModuleKind.Executable, Sources = [main], PublicDependencies = ["WorkspaceLib"] }
            ],
            Targets = ["WorkspaceApp"]
        };
    }

    private static async Task<NativeBuildResult> BuildAsync(NativeBuildRequest request)
    {
        NativeBuildResult result = await new NativeBuildEngine().BuildAsync(request);
        Check(result.Succeeded, "fixture build failed: " + result.Failure + "\n" +
            string.Join("\n", result.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));
        return result;
    }

    // UTF-8 철자를 대소문자를 가리지 않고 찾는다(ASCII 글자만 — clang은 경로 철자를 그대로 적는다).
    private static bool Contains(byte[] bytes, string text)
    {
        static byte Lower(byte value) => value is >= (byte)'A' and <= (byte)'Z' ? (byte)(value + 32) : value;
        byte[] wanted = System.Text.Encoding.UTF8.GetBytes(text).Select(Lower).ToArray();
        byte[] lowered = Array.ConvertAll(bytes, Lower);
        return lowered.AsSpan().IndexOf(wanted) >= 0;
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
