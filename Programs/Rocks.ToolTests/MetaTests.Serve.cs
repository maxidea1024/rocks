using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace Rocks.ToolTests;

// meta 시험 중 MetaCompiler serve 명령(빌드당 프로세스 하나 — Docs/Design/ReflectionHeaderParser.ko.md HP7c) 시험이다.
internal static partial class MetaTests
{
    private static void RegisterServe(MetaContext context)
    {
        var (suite, options, actualEnvironment, generator, _) = context;
        Process Start()
        {
            var start = new ProcessStartInfo(generator.EndsWith(".dll", StringComparison.OrdinalIgnoreCase) ? options.Optional("dotnet") ?? "dotnet" : generator)
            {
                WorkingDirectory = options.Root,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
                StandardOutputEncoding = new UTF8Encoding(false),
                StandardInputEncoding = new UTF8Encoding(false)
            };
            if (generator.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
            {
                start.ArgumentList.Add(generator);
            }

            start.ArgumentList.Add("serve");
            start.Environment.Clear();
            foreach ((string key, string? value) in actualEnvironment)
            {
                start.Environment[key] = value;
            }

            return Process.Start(start) ?? throw new InvalidOperationException("serve did not start");
        }

        // 함께 보낸 요청마다 응답 한 줄(같은 id·종료 코드·출력)이 오고, 입력을 닫으면 남은 요청을 마치고 0으로 끝난다. 받지 않는 명령(shader-parameters)은 응답 파일로 와도 종료 코드 2다.
        suite.Add("Meta.ServeAnswersEveryRequest", async () =>
        {
            string manifest = Path.Combine(options.Root, "Core", "Source", "Developer", "ReflectionTestFixtures", "ReflectionTestFixtures.rocksids.json");
            using TemporaryDirectory temporary = new();
            temporary.Write("refused.rsp", "shader-parameters\n--module\nProbe\n");
            using Process server = Start();
            Task<string> errors = server.StandardError.ReadToEndAsync();
            server.StandardInput.WriteLine(JsonSerializer.Serialize(new { id = 1, args = new[] { "ids", "verify-set", "--manifest", manifest } }));
            server.StandardInput.WriteLine(JsonSerializer.Serialize(new { id = 2, args = new[] { "ids", "verify-set" } }));
            server.StandardInput.WriteLine(JsonSerializer.Serialize(new { id = 3, args = new[] { "shader-parameters" } }));
            server.StandardInput.WriteLine(JsonSerializer.Serialize(new { id = 4, args = new[] { "@" + temporary.FilePath("refused.rsp") } }));
            server.StandardInput.Close();
            var answers = new Dictionary<long, (int Exit, string Out, string Error)>();
            string? line;
            while ((line = await server.StandardOutput.ReadLineAsync()) is not null)
            {
                using JsonDocument document = JsonDocument.Parse(line);
                JsonElement root = document.RootElement;
                answers[root.GetProperty("id").GetInt64()] = (root.GetProperty("exit").GetInt32(), root.GetProperty("stdout").GetString()!, root.GetProperty("stderr").GetString()!);
            }

            await server.WaitForExitAsync();
            Verify.Equal(0, server.ExitCode, "serve exits 0 after its input ends: " + await errors);
            Verify.Equal(4, answers.Count, "one answer per request");
            Verify.That(answers[1].Exit == 0 && answers[1].Out.Contains("PASS", StringComparison.Ordinal), "served command output: " + answers[1].Error);
            Verify.That(answers[2].Exit != 0 && answers[2].Error.Length != 0, "served command failure reaches the caller");
            foreach (long refused in new long[] { 3, 4 })
            {
                Verify.That(answers[refused].Exit == 2 && answers[refused].Error.Contains("is not served", StringComparison.Ordinal), "shader-parameters is not served");
            }
        });

        // 잘못된 요청 줄은 서버를 멈춘다(조용히 건너뛰지 않는다).
        suite.Add("Meta.ServeRejectsInvalidRequest", async () =>
        {
            using Process server = Start();
            Task<string> errors = server.StandardError.ReadToEndAsync();
            server.StandardInput.WriteLine("not json");
            server.StandardInput.Close();
            await server.StandardOutput.ReadToEndAsync();
            await server.WaitForExitAsync();
            Verify.Equal(2, server.ExitCode, "invalid request stops the server");
            Verify.That((await errors).Contains("invalid serve request", StringComparison.Ordinal), "invalid request diagnostic");
        });
    }
}
