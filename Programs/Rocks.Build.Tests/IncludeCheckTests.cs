using System.Text.Json.Nodes;
using Rocks.Build;
using Rocks.Tooling.Common;

/// <summary>
/// 정밀 include 검증(Docs/Design/BuildReuse 10장)을 검사한다. 실제 컴파일러로 한 번 빌드한 뒤 파일을 바꾸며 어느 번역 단위를 다시 돌려야
/// 한다고 하는지 본다. 규칙마다 다시 돌아야 하는 경우와 돌지 않아야 하는 경우가 있다.
/// <list type="bullet">
/// <item>철자 읽기: 앞쪽 <c>..</c>, <c>__has_include</c> 이름, 이름 목록 방식으로 돌아가는 철자.</item>
/// <item>판정: 앞선 자리와 뒤의 자리, include 스택, 대소문자, 확장자 없는 이름, 툴체인 이름, 이미 겹치던 이름, 삭제.</item>
/// <item>묶음, PCH, 강제 include, 생성 디렉터리.</item>
/// <item>찾는 자리의 순서: 상위 폴더, include 디렉터리 밖에서 연 헤더, 소스 옆에만 있던 <c>__has_include</c> 이름.</item>
/// <item>옛 기록의 이전, 방식 바꾸기, shadow 대조(맞은 판정과 틀린 판정, 실패한 재컴파일), 도는 중에 생기거나 사라지거나 다시 쓰인 파일.</item>
/// </list>
/// </summary>
internal static class IncludeCheckTests
{
    public static async Task RunAsync(NativeBuildRequest request, string root, Action<string> pass)
    {
        ReadsSpellings();
        pass("include check: leading parent steps, __has_include names and spellings that need the name list");

        string fixture = Directory.CreateDirectory(Path.Combine(root, "include check (정밀)")).FullName;
        ReadsFolders(request, new Files(Path.Combine(fixture, "folders")));
        pass("include check: links, drive roots, folders that the input check skips, and folders read late");
        var project = new Project(request, Path.Combine(fixture, "plain"));
        await project.BuildAsync(NativeIncludeCheck.On);
        ChangesResolution(project);
        await OrdersPlaces(new OrderProject(request, Path.Combine(fixture, "order")));
        pass("include check: only files that can be included instead make a translation unit stale");
        CapturesOnlyWhatWasThere(project);
        pass("include check: files that appear or vanish during a compile are not recorded as already there");
        await RejectsChangesDuringTheBuild(project);
        pass("include check: a build whose inputs change keeps no migrated state, and a changed included file fails its action");
        await RebuildsWithNewHeaders(project);
        pass("include check: a new earlier header is picked up by a real build and its removal is undone");
        await MigratesAndCompares(project);
        pass("include check: old records are kept without recompiling, and shadow mode tells right verdicts from wrong ones");

        await CoversBatchesAndPch(request, Path.Combine(fixture, "batches"));
        pass("include check: unity batches, precompiled headers and forced includes");
    }

    private static void ReadsSpellings()
    {
        void Expect(string text, int steps, string[] asked, string? unpredictable)
        {
            IncludeFeatures found = IncludeFeatures.Read(text);
            Check(found.ParentSteps == steps && found.Asked.SequenceEqual(asked) && (unpredictable is null ? found.Unpredictable is null
                    : found.Unpredictable?.Contains(unpredictable, StringComparison.Ordinal) == true),
                $"include features of\n{text}\nsteps {found.ParentSteps}, asked {string.Join(", ", found.Asked)}, unpredictable {found.Unpredictable}");
        }

        Expect("int value;\n", 0, [], null);
        Expect("#include <a.h>\n  #  include \"b/c.h\"\n#include \"./d.h\"\n", 0, [], null);
        Expect("#include \"../a.h\"\n#include <../../b/c.h>\n#include \"..\\d.h\"\n", 2, [], null);
        Expect("#if __has_include(<a.h>) && __has_include( \"b/c.h\" )\n#elif __has_include(<../d.h>)\n#endif\n", 1, ["../d.h", "a.h", "b/c.h"], null);
        // 이름을 묻지 않는 것, 주석과 문자열 안의 것.
        Expect("#ifdef __has_include\n#endif\n#if defined(__has_include) && !defined __has_include\n#endif\n", 0, [], null);
        Expect("// __has_include(<a.h>) #include_next <b.h>\n/* #include NAME */\nconst char* text = \"__has_include(<c.h>)\";\nconst char* raw = R\"(\n#embed \"d\"\n)\";\n",
            0, [], null);
        Expect("int my__has_include(int a);\nint import = embed;\n#define import_all 1\n", 0, [], null);
        // 찾는 자리를 철자로 알 수 없다.
        Expect("#define NAME <a.h>\n#include NAME\n", 0, [], "names a macro");
        // 알 수 없는 철자가 앞에 있어도 뒤의 것을 마저 읽는다.
        Expect("#include NAME\n#include <../a.h>\n#if __has_include(<b.h>)\n#endif\n", 1, ["b.h"], "names a macro");
        Expect("#include_next <a.h>\n", 0, [], "#include_next");
        Expect("#import <a.h>\n", 0, [], "#import");
        Expect("#embed \"a.bin\"\n", 0, [], "#embed");
        Expect("%:include_next <a.h>\n", 0, [], "#include_next");
        Expect("#pragma include_alias(\"a.h\", \"b.h\")\n#include \"c.h\"\n", 0, [], "include_alias");
        Expect("#if __has_include(NAME)\n#endif\n", 0, [], "names a macro");
        Expect("#if __has_include_next(<a.h>)\n#endif\n", 0, [], "__has_include_next");
        Expect("#if __has_embed(\"a\")\n#endif\n", 0, [], "__has_embed");
        Expect("#define HAS __has_include\n#if HAS(<a.h>)\n#endif\n", 0, [], "under another name");
        Expect("#define HAS(x) __has_include(x)\n", 0, [], "names a macro");
        Expect("#include <a/../b.h>\n", 0, [], "'..' after a directory name");
        Expect("#include <../a/../../b.h>\n", 2, [], "'..' after a directory name");
        Expect("#if 1 && __has_include \\\n  (<a.h>)\n#endif\n", 0, [], "split across lines");
        Expect("#include \"/usr/a.h\"\n", 0, [], "absolute");
        Expect("#include \"C:/a.h\"\n", 0, [], "absolute");
        // 원문만 보는 빠른 길이 놓치면 안 되는 철자다.
        Expect("#/* */include_next <a.h>\n", 0, [], "#include_next");
        Expect("#include /* */ NAME\n", 0, [], "names a macro");
        Expect("#include /* */ <../a.h>\n", 1, [], null);
        Expect("#inc\\\nlude_next <a.h>\n", 0, [], "split across lines");
        Expect("#\\\ninclude_next <a.h>\n", 0, [], "split across lines");
        Expect("// #include NAME\n#include <a.h>\n#endif// #import\n", 0, [], null);
        Expect("#include <a.h>", 0, [], null);
        Expect("#", 0, [], null);
    }

    private static void ReadsFolders(NativeBuildRequest request, Files files)
    {
        string output = Directory.CreateDirectory(files.At("out")).FullName;
        files.Write("seen/a.h", "");
        files.Write("late/b.h", "");
        var inventory = new IncludeInventory([files.At("seen")], [], output);
        // 훑지 않은 폴더를 나중에 처음 읽어도, 그 폴더가 그대로였으면 그때의 것이다.
        DateTime written = Directory.GetLastWriteTimeUtc(files.At("late"));
        Check(inventory.HasFile(files.At("late/b.h")) && inventory.Settled(files.At("late"), written.AddSeconds(1)) && !inventory.Settled(files.At("late"), written.AddSeconds(-1)),
            "a folder that was read late is trusted only when nothing was added since");
        Check(inventory.Settled(files.At("seen"), written.AddSeconds(-1)) && inventory.Settled(files.At("missing"), written) && inventory.Settled(files.At("out/obj"), written),
            "folders that are always settled");
        Check(inventory.Unindexed(files.At("seen")) is null && inventory.Unindexed(files.At("."))!.Directories.All(child => child.Name != "seen"), "what the name index already has is not asked again");

        // 드라이브 루트는 구분자 없는 모양으로 다니지만 그 드라이브의 현재 폴더가 아니다.
        if (OperatingSystem.IsWindows())
        {
            string drive = Path.GetPathRoot(Environment.SystemDirectory)!;
            string trimmed = IncludeInventory.Trim(drive);
            Check(inventory.Directory(trimmed)?.HasDirectory(Path.GetFileName(Path.GetDirectoryName(Environment.SystemDirectory)!)) == true &&
                IncludeInventory.Parent(trimmed + @"\a") == trimmed && IncludeInventory.Parent(trimmed) is null, "a drive root is read as the root");
        }

        // 첫 입력 확인이 열거하지 않는 폴더(중첩 작업 사본, 점으로 시작하는 폴더)의 헤더는 끝에 따로 확인한다.
        files.Write("seen/copy/.git", "gitdir: elsewhere\n");
        string nested = files.Write("seen/copy/n.h", "");
        string hidden = files.Write("seen/.cache/h.h", "");
        string source = files.Write("seen/s.cpp", "");
        var action = new NativeAction("A:compile:1", "A", "Compile", "", [], [], [source], [files.At("seen")], [], [], [], source);
        NativePlan plan = ActionGraph.Create(request with { RootDirectory = files.At("."), OutputDirectory = output, Targets = ["A"], Modules = [new() { Name = "A", Sources = [source] }] })
            with
        { Actions = [action] };
        var inputs = new BuildInputs(files.At("."), output, null, plan);
        Check(inputs.NoteDependency(files.At("seen/a.h"), "") && inputs.NoteDependency(source, "") && !inputs.NoteDependency(nested, "") && !inputs.NoteDependency(hidden, "") &&
            !inputs.NoteDependency(files.At("late/b.h"), ""), "only files that the input check lists are covered by it");

        // 툴체인의 링크도 그 이름으로 찾아진다. 자기를 품은 폴더를 가리키는 링크에는 들어가지 않는다.
        files.Write("sdk/usr/include/curses.h", "");
        files.Write("sdk/usr/include/real/part.h", "");
        try
        {
            File.CreateSymbolicLink(files.At("sdk/usr/include/ncurses.h"), files.At("sdk/usr/include/curses.h"));
            Directory.CreateSymbolicLink(files.At("sdk/usr/include/alias"), files.At("sdk/usr/include/real"));
            Directory.CreateSymbolicLink(files.At("sdk/usr/include/real/up"), files.At("sdk/usr"));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.WriteLine("  (toolchain links are not checked: " + error.Message.Trim() + ")");
            return;
        }

        ToolchainHeaders headers = ToolchainHeaders.Of(request.Toolchain with { OwnedRoots = new Dictionary<string, string> { ["sdk"] = files.At("sdk") } });
        Check(headers.HasFile("ncurses.h") && headers.Under("alias").Contains(Path.Combine("alias", "part.h")) && headers.Under("up").Count == 0, "linked toolchain headers are known by their link names");
    }

    private static void ChangesResolution(Project project)
    {
        bool windows = project.Request.Toolchain.Platform == NativePlatform.Windows;
        string[] all = [.. Project.Sources.Select(source => source.Name).Order(StringComparer.Ordinal)];
        project.Expect("nothing changed", []);

        // 아무도 찾지 않는 이름이다. 매크로로 적은 include만 이름 목록 방식이라 다시 돈다.
        project.WithFile("x/first/unrelated.h", "a new header that nobody includes", ["macro"]);
        project.WithFile("y/second/nest/unrelated.h", "a new header beside an opened one", ["macro"]);
        project.WithFile("src/unrelated.cpp", "a new source beside the sources", ["macro"]);

        // 앞선 자리와 뒤의 자리다.
        project.WithFile("x/first/value.h", "the same spelling in an earlier include directory", ["macro", "value"]);
        project.WithFile("z/third/value.h", "the same spelling in a later include directory", ["macro"]);
        project.WithFile("x/first/other/value.h", "the same name under another directory", ["macro"]);
        project.WithFile("x/first/nest/outer.h", "a nested spelling in an earlier include directory", ["macro", "stack"]);

        // include 스택: outer.h와 stack.cpp의 폴더를 deep/leaf.h보다 먼저 본다.
        project.WithFile("y/second/nest/deep/leaf.h", "the spelling beside the including header", ["macro", "stack"]);
        project.WithFile("src/deep/leaf.h", "the spelling beside the source that includes the including header", ["macro", "stack"]);
        project.WithFile("src/leaf.h", "only the last part of the spelling beside the source", ["macro", "stack"]);
        project.WithFile("w/deep/leaf.h", "the spelling where nobody looks", []);

        // 대소문자는 파일 시스템 규칙을 따른다.
        project.WithFile("x/first/VALUE.H", "another letter case in an earlier include directory",
            IncludeInventory.Names == StringComparer.OrdinalIgnoreCase ? ["macro", "value"] : ["macro"]);

        // 확장자와 무관하다. 지금의 이름 목록은 셋 모두 놓친다.
        project.WithFile("x/first/table.def", "a .def file", ["macro", "names"]);
        project.WithFile("x/first/plain", "a file without an extension", ["macro", "names"]);
        project.WithFile("x/first/part.cpp", "an included .cpp file", ["macro", "names"]);

        // ../ 철자는 앞선 자리의 상위 폴더에서 찾는다.
        project.WithFile("x/shared/up.h", "the parent of an earlier include directory", ["parent"]);
        project.WithFile("z/shared/up.h", "the parent of a later include directory", ["parent"]);
        project.WithFile("w/shared/up.h", "the same file under an unrelated parent", []);

        // 툴체인보다 먼저 찾는 자리의 툴체인 이름이다. 어느 번역 단위가 여는지는 보지 않는다.
        project.WithFile("x/first/time.h", "a toolchain name in an include directory", all);
        project.WithFile("x/first/Time.h", "a toolchain name in another letter case", IncludeInventory.Names == StringComparer.OrdinalIgnoreCase ? all : ["macro"]);
        project.WithFile("x/first/fresh/time.h", "a toolchain name where nobody looks", ["macro"]);
        project.WithFile("y/second/nest/time.h", "a toolchain name beside an opened header", ["macro", "stack"]);
        project.WithFile("z/third/sys/types.h", "a nested toolchain name", all);

        // __has_include로 물은 이름이다. 주석 안의 이름은 묻지 않는다.
        project.WithFile("z/third/optional.h", "a name asked for with __has_include appears in the last directory", ["asked", "macro"]);
        project.WithFile("src/optional.h", "the asked name appears beside the source", ["asked", "macro"]);
        project.WithFile("z/third/commented.h", "a name that only a comment asks for", ["macro"]);
        project.WithoutFile("y/second/present.h", "an asked and existing file disappears", ["asked", "macro"]);

        // 이미 겹치던 이름이다: 그대로면 다시 쓰고(위의 "nothing changed"), 쓰이지 않던 쪽을 지워도 다시 쓴다.
        project.WithoutFile("src/value.h", "a file that was already hidden disappears", ["macro"]);
        project.WithoutFile("y/second/unused.h", "an unopened header disappears", ["macro"]);

        // 연 헤더의 삭제, 수정, 이동이다.
        project.WithoutFile("y/second/value.h", "an opened header disappears", ["macro", "value"]);
        project.WithoutFile("z/third/deep/leaf.h", "a header opened through another disappears", ["macro", "stack"]);
        string moved = project.At("y/second/value.h");
        string content = File.ReadAllText(moved);
        File.Delete(moved);
        project.WithFile("z/third/value.h", "an opened header moves to another include directory", ["macro", "value"], content);
        File.WriteAllText(moved, content);
        File.WriteAllText(moved, content + "// edited\n");
        project.Expect("an opened header changes", ["macro", "value"]);
        File.WriteAllText(moved, content);
        project.Expect("every change was undone", []);
        Check(windows == OperatingSystem.IsWindows(), "the fixture runs on the host toolchain");
    }

    private static void CapturesOnlyWhatWasThere(Project project)
    {
        NativePlan plan = ActionGraph.Create(project.Request);
        NativeAction action = plan.Actions.Single(value => value.Kind == "Compile" && value.Source == project.At("src/value.cpp"));
        IReadOnlyList<DependencyEntry> dependencies = DependencyRecord.Read(action.DependencyRecord!)!;
        IncludeCheck Fresh()
        {
            var check = new IncludeCheck(NativeIncludeCheck.On, plan, project.Request.Toolchain, project.Request.RootDirectory, project.Request.OutputDirectory);
            check.Prepare();
            return check;
        }

        string earlier = project.At("x/first/value.h");
        string hidden = project.At("src/value.h");
        IncludeCheck before = Fresh();
        DateTime started = DateTime.UtcNow;
        File.WriteAllText(earlier, "// appeared while compiling\n");
        IncludeState state = before.Capture(action, dependencies, started);
        Check(state.Rivals.SequenceEqual([hidden]), "a file that appeared after the names were read is not recorded: " + string.Join(", ", state.Rivals));
        Check(Fresh().Difference(action, dependencies, state) is string reason && reason.Contains(earlier, StringComparison.Ordinal),
            "the next build sees the file that appeared while compiling");
        File.Delete(earlier);

        // 있던 파일이 사라졌거나, 사라졌다 다시 생겼을 수 있다. 옛 기록을 옮길 때는 컴파일한 때를 모르므로 지금 있는지만 본다.
        IncludeCheck vanishing = Fresh();
        Project.Gone(hidden, () =>
        {
            File.WriteAllText(hidden, "// written again\n");
            Check(vanishing.Capture(action, dependencies, started).Rivals.Count == 0, "a file written while compiling is not recorded as present");
            Check(vanishing.Capture(action, dependencies).Rivals.SequenceEqual([hidden]), "a migrated record takes what is there now");
            File.SetLastWriteTimeUtc(hidden, DateTime.UtcNow.AddDays(1));
            Check(vanishing.Capture(action, dependencies, started).Rivals.SequenceEqual([hidden]), "a file time in the future does not mean that the file was just written");
            File.Delete(hidden);
            Check(vanishing.Capture(action, dependencies, started).Rivals.Count == 0 && vanishing.Capture(action, dependencies).Rivals.Count == 0,
                "a file that vanished is not recorded as present");
        });
        Check(Fresh().Difference(action, dependencies, before.Capture(action, dependencies, started)) is null, "the hidden file is back");

        NativeAction asking = plan.Actions.Single(value => value.Kind == "Compile" && value.Source == project.At("src/asked.cpp"));
        IReadOnlyList<DependencyEntry> opened = DependencyRecord.Read(asking.DependencyRecord!)!;
        IncludeCheck answering = Fresh();
        Project.Gone(project.At("y/second/present.h"), () => state = answering.Capture(asking, opened, started));
        Check(state.Names == IncludeState.Unknown && Fresh().Difference(asking, opened, state) is not null, "an answer that changed while compiling is never trusted");

        // 잠긴 헤더는 상태를 알 수 없게 할 뿐이고, 풀리면 다시 읽는다.
        bool locked = true;
        var reading = new IncludeCheck(NativeIncludeCheck.On, plan, project.Request.Toolchain, project.Request.RootDirectory, project.Request.OutputDirectory,
            path => locked && path.EndsWith("value.h", StringComparison.Ordinal) ? throw new IOException("the file is locked") : File.ReadAllText(path));
        state = reading.Capture(action, dependencies);
        Check(state.Names == IncludeState.Unknown && state.Reason == "the file is locked", "a file that cannot be read makes the state unknown");
        locked = false;
        Check(reading.Capture(action, dependencies).Rivals.SequenceEqual([hidden]), "a failed read is not remembered");

        // 대상이 없는 링크는 컴파일러가 건너뛴다. 대상이 생기면 새 파일이다.
        string target = project.At("w/target.h");
        try
        {
            File.CreateSymbolicLink(earlier, target);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Console.WriteLine("  (links are not checked: " + error.Message.Trim() + ")");
            return;
        }

        state = Fresh().Capture(action, dependencies);
        Check(state.Rivals.SequenceEqual([hidden]), "a link without a target is not a file: " + string.Join(", ", state.Rivals));
        File.WriteAllText(target, "#pragma once\n");
        Check(Fresh().Difference(action, dependencies, state) is not null, "a link whose target appears is a new file");
        File.Delete(earlier);
        File.Delete(target);
    }

    // 명령줄의 순서는 q/inner, m, q, z다.
    private static async Task OrdersPlaces(OrderProject project)
    {
        await project.BuildAsync(NativeIncludeCheck.On);
        project.Expect("nothing changed", []);
        // mixed는 매크로로 적은 include가 있어 이름 목록을 함께 본다. 이름 목록에 없는 자리(상위 폴더)의 새 파일도 놓치면 안 된다.
        // q는 세 번째 include 디렉터리이면서 첫 번째의 상위 폴더다. shared.h는 세 번째로 찾은 것이라 두 번째 자리의 새 파일이 가린다.
        project.WithFile("m/shared.h", "a directory between the parent of the first and the directory itself", ["mixed", "up"]);
        project.WithFile("z/shared.h", "a later include directory", ["mixed"]);
        project.WithFile("m/side.h", "the name after '..' in a directory that is not a parent", ["mixed", "up"]);
        // 연 헤더가 어느 include 디렉터리에도 없으면 컴파일러의 기본 폴더에서 찾았을 수 있다. 그 폴더는 모든 include 디렉터리보다 뒤다.
        project.WithFile("z/local.h", "a header that was opened outside of every include directory", ["mixed", "quoted"]);
        project.WithFile("m/quoted.cpp", "the name of a source file", ["mixed"]);
        // 소스 옆의 파일은 꺾쇠로 물으면 없다. 이미 하나 있다고 새 파일을 지나치면 안 된다.
        project.WithFile("m/beside.h", "an asked name that only existed beside the source", ["beside", "mixed"]);
        project.WithFile("side.h", "the parent of a later include directory, which no name list covers", ["mixed", "up"]);
        project.WithFile("absent.h", "a name asked for with '..' that no name list covers", ["mixed"]);
        project.WithFile("unrelated.h", "another name in that parent", []);
    }

    private static async Task RejectsChangesDuringTheBuild(Project project)
    {
        string cache = Path.Combine(project.Request.OutputDirectory, "native-cache.json");
        await project.BuildAsync(NativeIncludeCheck.On);
        string source = project.At("src/names.cpp");
        string text = File.ReadAllText(source);
        // Windows에서는 소스를 루트 기준 상대 경로로 넘긴다.
        string passed = project.Request.Toolchain.Platform == NativePlatform.Windows
            ? new WorkspacePaths(project.Request.RootDirectory, project.Request.OutputDirectory).Relative(source) : source;

        // 이 액션이 끝난 바로 뒤에 changed를 고친다.
        async Task<NativeBuildResult> ChangeDuring(string changed)
        {
            string content = File.ReadAllText(changed);
            project.Settle();
            NativeBuildResult result = await new NativeBuildEngine().BuildAsync(project.Request with
            {
                IncludeCheck = NativeIncludeCheck.On,
                RunProcess = async (spec, stop) =>
                {
                    ProcessResult process = await ProcessRunner.RunAsync(spec, stop);
                    if (spec.Arguments.Contains(passed))
                    {
                        File.WriteAllText(changed, content + "// changed during the build\n");
                    }

                    return process;
                }
            });
            File.WriteAllText(changed, content);
            return result;
        }

        // 옛 기록만 있는 상태에서 하나만 다시 컴파일한다. 나머지의 이전은 바뀐 입력을 보고 했을 수 있어 남기지 않는다.
        Edit(cache, records => records.ForEach(record => record.Remove("Includes")));
        File.WriteAllText(source, text + "// edited\n");
        NativeBuildResult unstable = await ChangeDuring(project.At("x/first/readme.h"));
        Check(!unstable.Succeeded && unstable.Failure!.Contains("inputs changed", StringComparison.Ordinal), "a changed header makes the build fail: " + unstable.Failure);
        List<JsonObject> left = Records(cache);
        Check(left.Count == Project.Sources.Length - 1 && left.All(record => record["Includes"] is null && record["PreciseKey"] is null),
            $"an unstable build keeps no migrated state: {left.Count} records, {left.Count(record => record["Includes"] is not null)} migrated");
        NativeBuildResult next = await project.BuildAsync(NativeIncludeCheck.On);
        Check(project.Compiled(next).SequenceEqual(["names"]) && Records(cache).All(record => record["Includes"] is not null), "the next build migrates them again: " +
            string.Join(", ", project.Compiled(next)));

        // include한 .cpp는 빌드 처음과 끝의 입력 확인이 보지 않던 파일이다. 컴파일러가 읽은 내용과 기록할 해시가 다를 수 있다.
        File.WriteAllText(source, text);
        NativeBuildResult changed = await ChangeDuring(project.At("y/second/part.cpp"));
        Check(!changed.Succeeded && changed.Actions.Any(action => action.StdErr.Contains("changed during the action", StringComparison.Ordinal)),
            "an included .cpp that changes during its compile fails the action: " + changed.Failure);
        Check(project.Compiled(await project.BuildAsync(NativeIncludeCheck.On)).SequenceEqual(["names"]) && (await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0,
            "the build recovers");
    }

    private static async Task RebuildsWithNewHeaders(Project project)
    {
        Check(await project.RunAsync() == Project.InitialValues, "the first build: " + await project.RunAsync());
        // 앞선 자리의 새 헤더를 실제로 쓰는지, 다시 컴파일한 것이 그 번역 단위뿐인지 본다.
        string shadow = project.Write("x/first/value.h", "#pragma once\n#define VALUE 7\n");
        string asked = project.Write("z/third/optional.h", "#pragma once\n#define OPTIONAL 5\n");
        NativeBuildResult changed = await project.BuildAsync(NativeIncludeCheck.On);
        Check(project.Compiled(changed).SequenceEqual(["asked", "macro", "value"]), "new headers recompile: " + string.Join(", ", project.Compiled(changed)));
        Check(await project.RunAsync() == "value=7 stack=2 asked=5 names=14 parent=6 macro=7 clock=0", "new headers are used: " + await project.RunAsync());
        File.Delete(shadow);
        File.Delete(asked);
        await project.BuildAsync(NativeIncludeCheck.On);
        Check(await project.RunAsync() == Project.InitialValues, "deleting the new headers restores the values: " + await project.RunAsync());
        // 확장자 없는 이름은 옛 방식이 놓치던 것이다. 새 방식은 실제 빌드에서도 잡는다.
        string plain = project.Write("x/first/plain", "4\n");
        await project.BuildAsync(NativeIncludeCheck.On);
        Check((await project.RunAsync()).Contains("names=15", StringComparison.Ordinal), "a new file without an extension is used: " + await project.RunAsync());
        File.Delete(plain);
        Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions != 0 && (await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0, "the build settles");
    }

    private static async Task MigratesAndCompares(Project project)
    {
        string unrelated = project.At("x/first/unrelated.h");
        string cache = Path.Combine(project.Request.OutputDirectory, "native-cache.json");
        // 켠 빌드의 기록은 끈 빌드에서도 유효하다. 끈 빌드에서 새로 컴파일한 것에는 새 값이 없다.
        Check((await project.BuildAsync(NativeIncludeCheck.Off)).ExecutedActions == 0, "turning the check off must not recompile");
        File.WriteAllText(unrelated, "#pragma once\n");
        NativeBuildResult off = await project.BuildAsync(NativeIncludeCheck.Off);
        Check(project.Compiled(off).Length == Project.Sources.Length && off.IncludeCheck is null, "the name list recompiles everything: " + string.Join(", ", project.Compiled(off)));
        Check(!Records(cache).Any(record => record["Includes"] is not null), "the old check records no include state");

        // 옛 기록의 이전: 다시 컴파일하지 않고 새 값을 채우고, 채운 뒤에는 무관한 헤더에 다시 돌지 않는다.
        Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0, "old records are taken over without recompiling");
        Check(Records(cache).Count(record => record["Includes"] is not null) == Project.Sources.Length, "the include state is filled in");
        File.Delete(unrelated);
        Check(project.Compiled(await project.BuildAsync(NativeIncludeCheck.On)).SequenceEqual(["macro"]), "a migrated record ignores an unrelated header");
        // 이름 목록이 달라진 옛 기록은 옮기지 않는다. 그때 무엇이 없었는지 알 수 없다.
        await project.BuildAsync(NativeIncludeCheck.Off);
        foreach (JsonNode record in Edit(cache, records => records.ForEach(record => record.Remove("Includes"))))
        {
            Check(record["Includes"] is null, "the state is removed");
        }

        File.WriteAllText(unrelated, "#pragma once\n");
        Check(project.Compiled(await project.BuildAsync(NativeIncludeCheck.On)).Length == Project.Sources.Length, "an old record with another name list is not taken over");

        // 이름 목록이 보지 못하는 파일(.def)은 옛 key가 같아도 컴파일한 뒤에 생긴 것일 수 있다. 새것이면 그때 있던 것으로 옮기지 않는다.
        await project.BuildAsync(NativeIncludeCheck.On);
        string table = project.Write("x/first/table.def", "9,\n");
        Edit(cache, records => records.ForEach(record => record.Remove("Includes")));
        Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0, "old records are taken over");
        Check(project.Compiled(await project.BuildAsync(NativeIncludeCheck.On)).SequenceEqual(["names"]), "a file that the name list cannot see is not taken for an old one");
        Check((await project.RunAsync()).Contains("names=15", StringComparison.Ordinal), "the new table is used");
        if (OperatingSystem.IsWindows())
        {
            // 이제 새 표가 연 파일이고 원래 표가 그것과 겹치는 파일이다.
            foreach (string path in new[] { table, project.At("y/second/table.def") })
            {
                File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddDays(-2));
                File.SetCreationTimeUtc(path, DateTime.UtcNow.AddDays(-2));
            }

            Edit(cache, records => records.ForEach(record => record.Remove("Includes")));
            await project.BuildAsync(NativeIncludeCheck.On);
            Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0, "a file older than the compile is taken over");
        }

        File.Delete(table);
        await project.BuildAsync(NativeIncludeCheck.On);
        Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0, "the build settles after the migration");

        // shadow: 지금 방식으로 정하고, 다시 쓸 수 있던 것이 정말 같았는지 센다.
        File.Delete(unrelated);
        NativeBuildResult shadow = await project.BuildAsync(NativeIncludeCheck.Shadow);
        IncludeCheckReport report = shadow.IncludeCheck!;
        Check(project.Compiled(shadow).Length == Project.Sources.Length && report.Avoidable == Project.Sources.Length - 1 && report.Differences.Count == 0 && report.Stricter.Count == 0,
            $"shadow counts what it could have reused: {report.Avoidable}, {string.Join(", ", report.Differences)}, {string.Join(", ", report.Stricter)}");
        // main.cpp도 컴파일 액션이다.
        int compiles = Project.Sources.Length + 1;
        string log = Path.Combine(project.Request.OutputDirectory, IncludeCheck.LogFileName);
        Check(File.ReadAllLines(log)[^1].Contains($"Include check (shadow): compared={compiles} of {compiles}; avoidable={Project.Sources.Length - 1} ",
            StringComparison.Ordinal), "the log keeps one line for each build: " + File.ReadAllText(log));

        // 문제가 없는 빌드도 견준 수를 남긴다. 검증이 돌지 않은 빌드와 구별된다.
        NativeBuildResult quiet = await project.BuildAsync(NativeIncludeCheck.Shadow);
        Check(quiet.ExecutedActions == 0 && quiet.IncludeCheck!.Compared == compiles && quiet.IncludeCheck.Adopted == 0 &&
            File.ReadAllLines(log)[^1].EndsWith($"compared={compiles} of {compiles}; avoidable=0 (0.0 s of compiling); wrong=0; stricter=0", StringComparison.Ordinal),
            "a build without findings still says what it compared: " + File.ReadAllLines(log)[^1]);
        Edit(cache, records => records.ForEach(record => record.Remove("Includes")));
        NativeBuildResult adopting = await project.BuildAsync(NativeIncludeCheck.Shadow);
        Check(adopting.IncludeCheck!.Compared == 0 && adopting.IncludeCheck.Adopted == compiles &&
            File.ReadAllLines(log)[^1].Contains("had no include results", StringComparison.Ordinal), "old records say why nothing was compared: " + File.ReadAllLines(log)[^1]);

        // 새 방식만 다시 돌리라고 하는 경우다.
        string plain = project.Write("x/first/plain", "4\n");
        NativeBuildResult stricter = await project.BuildAsync(NativeIncludeCheck.Shadow);
        Check(stricter.ExecutedActions == 0 && stricter.IncludeCheck!.Stricter.Count == 2 && stricter.IncludeCheck.Stricter.Values.Any(reason => reason.Contains(plain, StringComparison.Ordinal)),
            "shadow reports what only the new check rejects: " + string.Join(", ", stricter.IncludeCheck!.Stricter));
        File.Delete(plain);

        // 틀린 판정: 새로 생길 파일을 "그때도 있던 것"으로 고쳐 두면 다시 쓰라고 한다. shadow가 실제 결과와 견줘 알린다.
        string earlier = project.At("x/first/value.h");
        Edit(cache, records => records.ForEach(record => (record["Includes"]?["Rivals"] as JsonArray)?.Add(earlier)));
        File.WriteAllText(earlier, "#pragma once\n#define VALUE 7\n");
        NativeBuildResult wrong = await project.BuildAsync(NativeIncludeCheck.Shadow);
        Check(wrong.IncludeCheck!.Differences.Count == 1 && wrong.IncludeCheck.Differences.Values.Single().Contains("value.h", StringComparison.Ordinal),
            "shadow finds a wrong verdict: " + string.Join(", ", wrong.IncludeCheck.Differences));
        Check((await project.RunAsync()).StartsWith("value=7 ", StringComparison.Ordinal), "shadow still decides with the name list");
        File.Delete(earlier);
        await project.BuildAsync(NativeIncludeCheck.On);

        // 켠 빌드가 틀린 판정으로 낡은 것을 다시 썼으면, 되돌린 첫 빌드가 다시 컴파일한다. shadow는 무엇이 틀렸는지도 알린다.
        foreach (NativeIncludeCheck fallback in new[] { NativeIncludeCheck.Shadow, NativeIncludeCheck.Off })
        {
            Edit(cache, records => records.ForEach(record => (record["Includes"]?["Rivals"] as JsonArray)?.Add(earlier)));
            File.WriteAllText(earlier, "#pragma once\n#define VALUE 7\n");
            await project.BuildAsync(NativeIncludeCheck.On);
            Check((await project.BuildAsync(NativeIncludeCheck.On)).ExecutedActions == 0 && !(await project.RunAsync()).StartsWith("value=7 ", StringComparison.Ordinal),
                "the altered record makes the build reuse an old object: " + await project.RunAsync());
            NativeBuildResult healed = await project.BuildAsync(fallback);
            Check((await project.RunAsync()).StartsWith("value=7 ", StringComparison.Ordinal), $"{fallback} recompiles the old object: {await project.RunAsync()}");
            Check(fallback == NativeIncludeCheck.Off || (healed.IncludeCheck!.Differences.Count == 1 && healed.IncludeCheck.Differences.Values.Single().Contains("value.h", StringComparison.Ordinal)),
                "shadow names what was reused wrongly: " + string.Join(", ", healed.IncludeCheck?.Differences.Values ?? []));
            File.Delete(earlier);
            await project.BuildAsync(fallback);
            await project.BuildAsync(NativeIncludeCheck.On);
        }

        // 틀린 판정이 컴파일을 깨뜨리면 견줄 의존 기록이 없다. 실패 자체가 틀렸다는 증거다.
        Edit(cache, records => records.ForEach(record => (record["Includes"]?["Rivals"] as JsonArray)?.Add(earlier)));
        File.WriteAllText(earlier, "#error hidden\n");
        project.Settle();
        NativeBuildResult broken = await new NativeBuildEngine().BuildAsync(project.Request with { IncludeCheck = NativeIncludeCheck.Shadow });
        Check(!broken.Succeeded && broken.IncludeCheck!.Differences.Values.Any(reason => reason.Contains("failed", StringComparison.Ordinal)),
            "shadow reports a rerun that fails: " + string.Join(", ", broken.IncludeCheck!.Differences));
        File.Delete(earlier);
        await project.BuildAsync(NativeIncludeCheck.On);

        // 계획에 없고 출력도 없는 기록은 남지 않는다.
        Edit(cache, records => { }, all => all["Gone:compile:x:1"] = JsonNode.Parse("""{"Key":"k","Outputs":{"/nowhere/a.obj":{"Hash":"h","Size":1,"ModifiedTicks":1,"FileId":""}}}"""));
        await project.BuildAsync(NativeIncludeCheck.On);
        Check(!File.ReadAllText(cache).Contains("Gone:compile", StringComparison.Ordinal), "a record without outputs is dropped");

        string? previous = Environment.GetEnvironmentVariable(NativeIncludeChecks.Variable);
        try
        {
            foreach ((string? value, NativeIncludeCheck? expected) in new (string?, NativeIncludeCheck?)[]
                     { (null, NativeIncludeCheck.On), ("on", NativeIncludeCheck.On), ("shadow", NativeIncludeCheck.Shadow), ("off", NativeIncludeCheck.Off), ("yes", null) })
            {
                Environment.SetEnvironmentVariable(NativeIncludeChecks.Variable, value);
                NativeIncludeCheck? read;
                try
                {
                    read = NativeIncludeChecks.FromEnvironment();
                }
                catch (ArgumentException error) when (error.Message.Contains("ROCKS_INCLUDE_CHECK must be on, shadow or off (got 'yes')", StringComparison.Ordinal))
                {
                    read = null;
                }

                Check(read == expected, $"{NativeIncludeChecks.Variable}={value}: {read}");
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(NativeIncludeChecks.Variable, previous);
        }
    }

    private static async Task CoversBatchesAndPch(NativeBuildRequest request, string fixture)
    {
        var files = new Files(fixture);
        files.Write("early/readme.h", "#pragma once\n");
        files.Write("late/pch.h", "#pragma once\n#include <inpch.h>\n");
        files.Write("late/inpch.h", "#pragma once\n#define IN_PCH 1\n");
        files.Write("late/member.h", "#pragma once\n#define MEMBER 2\n");
        string[] sources = [.. Enumerable.Range(0, 4).Select(index => files.Write($"src/unit{index}.cpp",
            (index == 2 ? "#include <member.h>\n" : "") + $"int Unit{index}() noexcept {{ return IN_PCH{(index == 2 ? " + MEMBER" : "")}; }}\n"))];
        string single = files.Write("src/single.cpp", "int Single() noexcept { return IN_PCH; }\n");
        string main = files.Write("app/main.cpp", "int Unit2() noexcept;\nint Single() noexcept;\nint main() { return Unit2() * 10 + Single(); }\n");
        var library = new NativeModuleInput
        {
            Name = "BatchLib",
            Sources = [.. sources, single],
            PrivateIncludeDirectories = [files.At("early"), files.At("late")],
            PrivatePchHeader = files.At("late/pch.h"),
            PrivatePchMinTus = 1,
            Unity = UnityMode.On,
            UnityAnchorFiles = int.MaxValue,
            UnityExclude = [single]
        };
        var application = new NativeModuleInput { Name = "BatchApp", Kind = NativeModuleKind.Executable, Sources = [main], PrivateDependencies = ["BatchLib"] };
        NativeBuildRequest build = request with
        {
            RootDirectory = fixture,
            OutputDirectory = files.At("out"),
            Modules = [library, application],
            Targets = ["BatchApp"],
            IncludeCheck = NativeIncludeCheck.On
        };
        files.Settle();
        NativeBuildResult first = await new NativeBuildEngine().BuildAsync(build);
        Check(first.Succeeded && first.UnityBatches == 1 && first.PchActions == 1, "batch and PCH fixture build: " + first.Failure +
            string.Join("\n", first.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));

        void Expect(string what, string relative, params string[] stale)
        {
            string path = files.Write(relative, "#pragma once\n");
            string[] actual = Stale(build, action => action.Kind == "Pch" ? "pch" : action.Members is null ? "single" : "batch");
            File.Delete(path);
            Check(actual.SequenceEqual(stale), $"{what}: {string.Join(", ", actual)}");
        }

        Check(Stale(build, action => action.Id).Length == 0, "the batch fixture settles");
        Expect("an unrelated header", "early/unrelated.h");
        // PCH의 헤더를 가리면 PCH와 그것을 쓰는 번역 단위가 모두 낡았다. 묶음 구성원의 헤더를 가리면 묶음만 낡았다.
        Expect("a header of the PCH is hidden", "early/inpch.h", "batch", "pch", "single");
        Expect("a header of one batch member is hidden", "early/member.h", "batch");
        // 강제 include한 정의 헤더는 절대 경로다. 같은 이름의 다른 파일은 관계없다.
        string definitions = Path.GetFileName(ModuleDefinitions.PathOf(build.OutputDirectory, "BatchLib"));
        Expect("the name of the forced definitions header in an unrelated folder", "early/deep/" + definitions);
        // 묶음은 저장소 루트를 맨 뒤의 include 디렉터리로 받는다. 툴체인보다는 먼저다.
        Expect("a toolchain name in the root folder", "time.h", "batch");
        Expect("another name in the root folder", "member.h");
    }

    // 다시 돌려야 한다고 판정한 컴파일의 이름이다(컴파일하지 않는다).
    private static string[] Stale(NativeBuildRequest request, Func<NativeAction, string> name)
    {
        NativePlan plan = ActionGraph.Create(request);
        var check = new IncludeCheck(NativeIncludeCheck.On, plan, request.Toolchain, request.RootDirectory, request.OutputDirectory);
        var inputs = new BuildInputs(request.RootDirectory, request.OutputDirectory, request.Toolchain, plan) { Includes = check };
        CompileFreshness freshness = CompileFreshness.Of(plan.Actions, Fingerprints.Toolchain(request.Toolchain), new IncrementalStore(request.OutputDirectory), inputs, 4,
            CancellationToken.None);
        return [.. plan.Actions.Where(action => action.Kind is "Compile" or "Pch" && !freshness.IsCurrent(action)).Select(name).Order(StringComparer.Ordinal)];
    }

    private static List<JsonObject> Records(string cache) =>
        [.. JsonNode.Parse(File.ReadAllText(cache))!["Actions"]!.AsObject().Where(pair => pair.Key.StartsWith("CheckLib:compile:", StringComparison.Ordinal)).Select(pair => pair.Value!.AsObject())];

    private static List<JsonObject> Edit(string cache, Action<List<JsonObject>> edit, Action<JsonObject>? editAll = null)
    {
        JsonNode index = JsonNode.Parse(File.ReadAllText(cache))!;
        List<JsonObject> records = [.. index["Actions"]!.AsObject().Select(pair => pair.Value!.AsObject())];
        edit(records);
        editAll?.Invoke(index["Actions"]!.AsObject());
        File.WriteAllText(cache, index.ToJsonString());
        return records;
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    private class Files(string folder)
    {
        public string At(string relative) => Path.GetFullPath(Path.Combine(folder, relative));

        public string Write(string relative, string content)
        {
            string path = At(relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
            return path;
        }

        // 방금 쓴 파일과 폴더에 1초 앞선 시각을 적는다. 빌드를 시작하기 바로 앞에서 부른다. 빌드는 컴파일 시작과 50 ms 안에 바뀐 것을 도는 중에 바뀐
        // 것으로 보는데, 빠른 컴퓨터에서는 작은 빌드가 그 안에 컴파일을 시작한다. 출력 폴더(out)의 파일은 빌드 기록의 것이라 그대로 둔다.
        public void Settle()
        {
            DateTime settled = DateTime.UtcNow.AddSeconds(-1);
            // 빌드가 처음 만들면 그것을 품은 폴더의 시각이 바뀐다.
            string output = Directory.CreateDirectory(At("out")).FullName;
            var pending = new Stack<string>([At(".")]);
            while (pending.TryPop(out string? directory))
            {
                foreach (string path in Directory.EnumerateFiles(directory).Where(path => File.GetLastWriteTimeUtc(path) > settled))
                {
                    File.SetLastWriteTimeUtc(path, settled);
                }

                foreach (string child in Directory.EnumerateDirectories(directory).Where(child => child != output))
                {
                    pending.Push(child);
                }

                if (Directory.GetLastWriteTimeUtc(directory) > settled)
                {
                    Directory.SetLastWriteTimeUtc(directory, settled);
                }
            }
        }
    }

    // 모듈 하나와 실행 파일로 된 빌드다.
    private class Fixture(string folder) : Files(folder)
    {
        private readonly NativeBuildEngine engine = new();

        public required NativeBuildRequest Request { get; init; }

        public async Task<NativeBuildResult> BuildAsync(NativeIncludeCheck mode)
        {
            Settle();
            NativeBuildResult result = await engine.BuildAsync(Request with { IncludeCheck = mode });
            Check(result.Succeeded, "include check fixture build failed: " + result.Failure + "\n" +
                string.Join("\n", result.Actions.Where(action => !action.Succeeded).Select(action => action.StdOut + action.StdErr)));
            return result;
        }

        public async Task<string> RunAsync() => (await ProcessRunner.RunAsync(new(Path.Combine(Request.OutputDirectory, "bin", "CheckApp" + (OperatingSystem.IsWindows() ? ".exe" : "")), [],
            Request.OutputDirectory, Request.Toolchain.Environment))).StdOut.Trim();

        public string[] Compiled(NativeBuildResult result)
        {
            Dictionary<string, string> sources = ActionGraph.Create(Request).Actions.Where(action => action.Kind == "Compile").ToDictionary(action => action.Id, action => action.Source!);
            return [.. result.Actions.Where(action => action.Kind == "Compile" && action.Executed).Select(action => Path.GetFileNameWithoutExtension(sources[action.Id])).Order(StringComparer.Ordinal)];
        }

        public void Expect(string what, string[] stale)
        {
            string[] actual = Stale(Request, action => Path.GetFileNameWithoutExtension(action.Source!));
            Check(actual.SequenceEqual(stale), $"{what}: expected [{string.Join(", ", stale)}], got [{string.Join(", ", actual)}]");
        }

        public void WithFile(string relative, string what, string[] stale, string content = "#pragma once\n")
        {
            string path = At(relative);
            // 대소문자만 다른 파일이 이미 있으면 새 파일이 아니다.
            Check(!File.Exists(path), "the fixture already has " + path);
            Write(relative, content);
            Expect(what + " (" + relative + ")", stale);
            File.Delete(path);
            for (string directory = Path.GetDirectoryName(path)!; !Directory.EnumerateFileSystemEntries(directory).Any(); directory = Path.GetDirectoryName(directory)!)
            {
                Directory.Delete(directory);
            }
        }

        public void WithoutFile(string relative, string what, string[] stale)
        {
            Gone(At(relative), () => Expect(what + " (" + relative + ")", stale));
        }

        // 파일을 지우고 부른 뒤 내용과 수정 시각을 되돌린다.
        public static void Gone(string path, Action during)
        {
            string content = File.ReadAllText(path);
            DateTime written = File.GetLastWriteTimeUtc(path);
            File.Delete(path);
            during();
            File.WriteAllText(path, content);
            File.SetLastWriteTimeUtc(path, written);
        }
    }

    // 번역 단위마다 include 규칙 하나를 쓰는 모듈이다. include 디렉터리의 순서는 x/first, y/second, z/third다.
    private sealed class Project : Fixture
    {
        public const string InitialValues = "value=1 stack=2 asked=3 names=14 parent=6 macro=1 clock=0";

        public static readonly (string Name, string Text)[] Sources =
        [
            ("value", "#include <value.h>\nint Read_value() noexcept { return VALUE; }\n"),
            ("stack", "#include <nest/outer.h>\nint Read_stack() noexcept { return LEAF; }\n"),
            ("asked", "// __has_include(<commented.h>)\n#if __has_include(<present.h>)\n#define PRESENT 3\n#else\n#define PRESENT 4\n#endif\n" +
                "#if __has_include(<optional.h>)\n#include <optional.h>\n#else\n#define OPTIONAL PRESENT\n#endif\nint Read_asked() noexcept { return OPTIONAL; }\n"),
            ("names", "static const int Values[] = {\n#include <table.def>\n#include <plain>\n};\n#include <part.cpp>\nint Read_names() noexcept { return Values[0] + Values[1] + PART; }\n"),
            ("parent", "#include <../shared/up.h>\nint Read_parent() noexcept { return UP; }\n"),
            ("macro", "#define NAME <value.h>\n#include NAME\nint Read_macro() noexcept { return VALUE; }\n"),
            ("clock", "#include <time.h>\nint Read_clock() noexcept { return sizeof(time_t) == 0 ? 1 : 0; }\n")
        ];

        [System.Diagnostics.CodeAnalysis.SetsRequiredMembers]
        public Project(NativeBuildRequest template, string folder) : base(folder)
        {
            Write("x/first/readme.h", "#pragma once\n");
            Write("y/second/value.h", "#pragma once\n#define VALUE 1\n");
            // 처음부터 겹치는 이름이다. 꺾쇠 include라 쓰이지 않는다.
            Write("src/value.h", "#pragma once\n#define VALUE 9\n");
            Write("y/second/unused.h", "#pragma once\n");
            Write("y/second/nest/outer.h", "#pragma once\n#include \"deep/leaf.h\"\n");
            Write("z/third/deep/leaf.h", "#pragma once\n#define LEAF 2\n");
            Write("y/second/present.h", "#pragma once\n");
            Write("y/second/table.def", "8,\n");
            Write("y/second/plain", "3\n");
            Write("y/second/part.cpp", "#define PART 3\n");
            Write("y/shared/up.h", "#pragma once\n#define UP 6\n");
            Write("w/readme.h", "#pragma once\n");
            string[] sources = [.. Sources.Select(source => Write($"src/{source.Name}.cpp", source.Text))];
            string main = Write("app/main.cpp", "#include <stdio.h>\n" + string.Concat(Sources.Select(source => $"int Read_{source.Name}() noexcept;\n")) + "int main()\n{\n    printf(\"" +
                string.Join(' ', Sources.Select(source => source.Name + "=%d")) + "\", " + string.Join(", ", Sources.Select(source => $"Read_{source.Name}()")) + ");\n    return 0;\n}\n");
            Request = template with
            {
                RootDirectory = At("."),
                OutputDirectory = At("out"),
                Targets = ["CheckApp"],
                Modules =
                [
                    new() { Name = "CheckLib", Sources = sources, PrivateIncludeDirectories = [At("x/first"), At("y/second"), At("z/third")] },
                    new() { Name = "CheckApp", Kind = NativeModuleKind.Executable, Sources = [main], PrivateDependencies = ["CheckLib"] }
                ]
            };
        }
    }

    // 찾는 자리의 순서만 보는 모듈이다.
    private sealed class OrderProject : Fixture
    {
        [System.Diagnostics.CodeAnalysis.SetsRequiredMembers]
        public OrderProject(NativeBuildRequest template, string folder) : base(folder)
        {
            Write("q/inner/readme.h", "#pragma once\n");
            Write("m/readme.h", "#pragma once\n");
            Write("z/readme.h", "#pragma once\n");
            Write("q/side.h", "#pragma once\n");
            Write("q/shared.h", "#pragma once\n#define SHARED 1\n");
            Write("src/local.h", "#pragma once\n#define LOCAL 2\n");
            Write("src/beside.h", "#pragma once\n");
            string up = Write("src/up.cpp", "#include <../side.h>\n#include <shared.h>\nint Read_up() noexcept { return SHARED; }\n");
            string quoted = Write("src/quoted.cpp", "#include \"local.h\"\nint Read_quoted() noexcept { return LOCAL; }\n");
            string beside = Write("src/beside.cpp", "#if __has_include(<beside.h>)\n#error found\n#endif\nint Read_beside() noexcept { return 3; }\n");
            string mixed = Write("src/mixed.cpp", "#define NAME <shared.h>\n#include NAME\n#include <../side.h>\n#if __has_include(<../absent.h>)\n#endif\nint Read_mixed() noexcept { return SHARED; }\n");
            string main = Write("app/main.cpp", "int Read_up() noexcept;\nint main() { return Read_up(); }\n");
            Request = template with
            {
                RootDirectory = At("."),
                OutputDirectory = At("out"),
                Targets = ["OrderApp"],
                Modules =
                [
                    new() { Name = "OrderLib", Sources = [up, quoted, beside, mixed], PrivateIncludeDirectories = [At("q/inner"), At("m"), At("q"), At("z")] },
                    new() { Name = "OrderApp", Kind = NativeModuleKind.Executable, Sources = [main], PrivateDependencies = ["OrderLib"] }
                ]
            };
        }
    }
}
