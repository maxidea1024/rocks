using Rocks.Build.Cli;

namespace Rocks.Build.IntegrationTests;

// 도구의 진단 없이 실패한 action이 Visual Studio 오류 목록에 잡히는 한 줄을 내는지 본다(Docs/Design/ProjectFiles.ko.md 7.1절).
internal static class IdeErrorLineTests
{
    public static void Run()
    {
        NativeActionResult Result(bool succeeded, int exitCode, string stderr) =>
            new("fixture", "Fixture", "Link", true, succeeded, exitCode, "", stderr, "bin/Fixture.exe");

        Expect(Result(false, -1, "\nLink action for bin/Fixture.exe exceeded its 20-minute time limit.\nTemporary output retained"),
            "error RB0001: Link action for bin/Fixture.exe exceeded its 20-minute time limit.");
        Expect(Result(false, -1, ""), "error RB0001: Link action for bin/Fixture.exe failed.");
        Expect(Result(false, 1, "a.cpp(1,1): error: expected ';'"), null);
        Expect(Result(true, 0, "a.cpp(1,1): note"), null);
        Console.WriteLine("PASS IDE error line: actions that fail without tool diagnostics reach the Error List");
    }

    private static void Expect(NativeActionResult action, string? expected)
    {
        string? actual = BuildCommand.IdeErrorLine(action);
        if (actual != expected)
        {
            throw new InvalidOperationException($"IDE error line mismatch: expected '{expected ?? "(none)"}', got '{actual ?? "(none)"}'.");
        }
    }
}
