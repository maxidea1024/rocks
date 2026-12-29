using System.Text;
using Rocks.Build.Cli;
using Rocks.Build.Rules;
using Rocks.Tooling.Common;

namespace Rocks.Build.IntegrationTests;

/// <summary>
/// 셰이더 파라미터 단계가 MetaCompiler에 인자를 넘기는 방법의 시험이다. 깊은 작업 폴더에서 의존이 많은 모듈은 인자가 Windows 명령줄 한도를
/// 넘는다. 이 시험 프로그램이 MetaCompiler 대역이 되어 실제 프로세스가 받은 인자를 적는다.
/// </summary>
internal static class ShaderParameterRunnerTests
{
    private const string ReceivedFile = "received.txt";

    /// <summary>MetaCompiler 대역이다. 응답 파일의 인자를 그대로 <c>--output-root</c> 폴더에 적는다.</summary>
    internal static int ToolStandIn(string responseFile)
    {
        string[] arguments = File.ReadAllLines(responseFile, new UTF8Encoding(false));
        string output = arguments[Array.IndexOf(arguments, "--output-root") + 1];
        Directory.CreateDirectory(output);
        File.WriteAllLines(Path.Combine(output, ReceivedFile), arguments, new UTF8Encoding(false));
        return 0;
    }

    internal static async Task RunAsync(NativeToolchain toolchain, string fixture)
    {
        string root = Path.GetFullPath(fixture);
        var context = new BuildContext(root, Path.Combine(root, "out"), toolchain.Platform, toolchain.Architecture, NativeConfiguration.Debug);
        // include 디렉터리만으로 한도를 넘긴다. 공백과 한글이 있어도 그대로 가야 한다.
        string[] directories = [.. Enumerable.Range(0, 400).Select(index => Path.Combine(root, "깊은 폴더", $"{index:D3}-" + new string('d', 100)))];
        string header = Path.Combine(root, "Public", "Parameters.h");
        var module = new NativeModuleInput { Name = "LongCommand", PublicIncludeDirectories = [Path.Combine(root, "Public"), .. directories] };
        string outputRoot = Path.Combine(context.OutputDirectory, "Generated", module.Name, "ShaderParameters");
        var plan = new MetadataPlan([module], [], [])
        {
            ShaderParameters = [new ShaderParameterModule(module.Name, [new MetadataHeader(header, "Parameters.h", false)], outputRoot)]
        };
        Check(ResponseFile.ExceedsHostLimit("dotnet", directories) || !OperatingSystem.IsWindows(), "the fixture must exceed the command line limit");

        int exit = await ShaderParameterRunner.GenerateAsync(context, toolchain, plan, new FixtureTarget(module.Name),
            typeof(ShaderParameterRunnerTests).Assembly.Location, CancellationToken.None);
        Check(exit == 0, $"the shader parameter step returned {exit}");
        string[] received = File.ReadAllLines(Path.Combine(outputRoot, ReceivedFile), new UTF8Encoding(false));
        Check(received[0] == "shader-parameters" && received[Array.IndexOf(received, "--input") + 1] == header, "the command and its input must reach the tool");
        string[] included = [.. received.Where((_, index) => index > 0 && received[index - 1] == "--include-dir")];
        Check(included.SequenceEqual(module.PublicIncludeDirectories), "every include directory must reach the tool in order");

        // 한 줄에 인자 하나인 형식이라 나타낼 수 없는 인자는 거부한다(조용히 빠지면 뒤 인자의 짝이 어긋난다).
        foreach (string invalid in new[] { "", "a\nb", "a\rb" })
        {
            bool rejected = false;
            try
            {
                MetadataActions.WriteResponseFile(Path.Combine(root, "invalid.rsp"), ["x", invalid]);
            }
            catch (ArgumentException)
            {
                rejected = true;
            }

            Check(rejected && !File.Exists(Path.Combine(root, "invalid.rsp")), "an argument that a response file cannot carry must be rejected");
        }

        Console.WriteLine("[PASS] shader-parameter-command: arguments over the command line limit reach the tool");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }

    private sealed class FixtureTarget(string module) : TargetRules
    {
        public override string Name => "ShaderParameterFixture";

        public override IReadOnlyList<string> Modules => [module];
    }
}
