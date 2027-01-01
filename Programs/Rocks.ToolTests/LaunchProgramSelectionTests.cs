namespace Rocks.ToolTests;

/// <summary>
/// native 하니스가 Launch 시험을 등록하는 조건의 시험이다(Docs/Design/BuildTargets 3.8절 BS8d7). 시험 타깃이 만드는 프로그램 목록
/// (<c>--target-programs</c>·<c>--program</c>)으로 정하고, 만들어야 하는데 파일이 없으면 시험이 실패한다.
/// </summary>
internal static class LaunchProgramSelectionTests
{
    private const string EmbeddedHostTest = "Native.Launch.embedded-host";

    private const string ExitCodesTest = "Native.Launch.exit-codes";

    public static void Register(TestSuite suite)
    {
        suite.Add("Launch.ProgramsOfTheTestTarget", () =>
        {
            string[] all = ["--target-programs", .. Program("LaunchProbe"), .. Program("LaunchWindowedProbe"), .. Program("LaunchEmbeddedHost")];
            // 목록 없이 손으로 돌리면 전처럼 시험 실행 파일 옆에서 찾는다.
            Verify.That(Registered().Contains(ExitCodesTest), "a manual run registers the Launch tests");
            Verify.That(Registered(all).Contains(ExitCodesTest), "a target that builds the programs registers the Launch tests");
            Verify.Equal(OperatingSystem.IsWindows(), Registered(all).Contains(EmbeddedHostTest), "embedded host test");
            Verify.Equal(0, Registered("--target-programs").Count, "a target without the programs registers no Launch test");
            Verify.Equal(0, Registered(["--target-programs", .. Program("ShaderCompileWorker")]).Count, "other programs do not count");

            // Modular 시험 타깃에는 내장 진입 프로그램이 없다.
            string[] modular = ["--target-programs", "--host-module", "Host.dll", .. Program("LaunchProbe"), .. Program("LaunchWindowedProbe")];
            Verify.That(Registered(modular).Contains(ExitCodesTest), "a Modular target registers the Launch tests");
            Verify.That(!Registered(modular).Contains(EmbeddedHostTest), "a Modular target has no embedded host test");

            // 일부만 만드는 타깃은 구성 오류다. 빠진 프로그램의 시험을 조용히 빼지 않는다.
            string[][] partial = [["--target-programs", .. Program("LaunchProbe"), .. Program("LaunchWindowedProbe")],
                ["--target-programs", .. Program("LaunchEmbeddedHost")]];
            foreach (string[] arguments in partial)
            {
                try
                {
                    _ = Registered(arguments);
                }
                catch (ArgumentException error)
                {
                    Verify.Contains("builds only some of the Launch test programs", error.Message, "partial program list");
                    continue;
                }

                throw new InvalidOperationException("A partial list of Launch test programs was accepted");
            }
        });
        suite.Add("Launch.MissingProgramOfTheTestTargetFails", async () =>
        {
            using TemporaryDirectory temporary = new();
            string missing = temporary.FilePath("LaunchProbe.exe");
            using StringWriter output = new();
            using StringWriter errors = new();
            TestSuite inner = new(output, errors);
            LaunchTests.Register(inner, Options.Parse(["--root", temporary.Root, "--native-executable", temporary.FilePath("Tests.exe"), "--target-programs",
                "--program", "LaunchProbe=" + missing, .. Program("LaunchWindowedProbe"), .. Program("LaunchEmbeddedHost")]), new Dictionary<string, string?>());
            Verify.Equal(1, await inner.RunAsync(null, 1, 1, [ExitCodesTest]), "a program that the target builds is missing");
            Verify.Contains("Launch test executable missing: " + missing, errors.ToString(), "missing program diagnostic");
        });
    }

    private static string[] Program(string name) => ["--program", name + "=" + name + ".exe"];

    private static IReadOnlyCollection<string> Registered(params string[] arguments)
    {
        TestSuite inner = new(TextWriter.Null, TextWriter.Null);
        LaunchTests.Register(inner, Options.Parse(["--root", ".", "--native-executable", "Tests.exe", .. arguments]), new Dictionary<string, string?>());
        return inner.Names;
    }
}
