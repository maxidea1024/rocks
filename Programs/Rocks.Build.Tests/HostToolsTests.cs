using Rocks.Build;
using Rocks.Build.Cli;

/// <summary>짓지 않은 도구와 빠진 빌드 입력의 오류가 무엇이 없고 무엇을 할지 말하는지 본다.</summary>
internal static class HostToolsTests
{
    public static void Run(string root, Action<string> pass)
    {
        string folder = Path.Combine(root, "host tools");
        Directory.CreateDirectory(folder);
        string built = HostTools.PathOf(folder, "Rocks.MetaCompiler");
        string message = Missing(() => HostTools.Require(built));
        Check(message.Contains(built, StringComparison.Ordinal) && message.Contains("-t:BootstrapTools", StringComparison.Ordinal), message);

        Directory.CreateDirectory(Path.GetDirectoryName(built)!);
        File.WriteAllText(built, "");
        HostTools.Require(built);

        string installed = Path.Combine(folder, "sdk", "Tools", "Rocks.MetaCompiler", "Rocks.MetaCompiler.dll");
        message = Missing(() => HostTools.Require(installed));
        Check(message.Contains(installed, StringComparison.Ordinal) && message.Contains("SDK", StringComparison.Ordinal) &&
            !message.Contains("BootstrapTools", StringComparison.Ordinal), message);

        string input = Path.Combine(folder, "missing.txt");
        message = Missing(() => Fingerprints.Paths([input]));
        Check(message.Contains(input, StringComparison.Ordinal), message);
        pass("a build tool that is not built and a missing build input are named, with the command that builds the tools");
    }

    private static string Missing(Action action)
    {
        try
        {
            action();
        }
        catch (FileNotFoundException error)
        {
            return error.Message;
        }

        throw new InvalidOperationException("a missing file must be reported");
    }

    private static void Check(bool condition, string detail)
    {
        if (!condition)
        {
            throw new InvalidOperationException("host tools: " + detail);
        }
    }
}
