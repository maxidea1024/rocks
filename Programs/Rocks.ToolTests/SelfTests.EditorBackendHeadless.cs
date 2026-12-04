using Rocks.Tooling.Checks;

namespace Rocks.ToolTests;

// self 시험 중 에디터 편집 기반 headless 정책 검사다(Docs/Design/RocksStrata 4.3절 — editor-backend-headless). EditorBackend 빌드 규칙이
// UI·창·그래픽 backend 모듈에 의존하면 거부하고, 주석의 이름과 Graphics·RenderBase·ObjectRuntime 의존은 통과한다.
internal static partial class SelfTests
{
    private static void RegisterEditorBackendHeadless(TestSuite suite, Options options)
    {
        suite.Add("Policy.RepositoryEditorBackendHeadless", () => NoFailures(PolicyChecks.EditorBackendHeadless(options.Root)));
        suite.Add("Policy.EditorBackendHeadlessControls", () =>
        {
            using TemporaryDirectory temporary = new();
            const string file = "Engine/Source/Editor/EditorBackend/EditorBackend.Build.cs";
            temporary.Write(file, string.Join('\n',
                "// No \"UiFramework\" or \"D3D11Graphics\" here: the backend runs headless.",
                "public sealed class EditorBackend : EngineModuleRules",
                "{",
                "    protected override string[] PublicDependencies => [\"ObjectRuntime\", \"Graphics\", \"RenderBase\"];",
                "}",
                ""));
            NoFailures(PolicyChecks.EditorBackendHeadless(temporary.Root));

            void ExpectOne(string label, string dependencies)
            {
                temporary.Write(file, $"public sealed class EditorBackend : EngineModuleRules\n{{\n    protected override string[] PrivateDependencies => [{dependencies}];\n}}\n");
                var failures = PolicyChecks.EditorBackendHeadless(temporary.Root);
                Verify.That(failures.Count == 1 && failures[0].Rule == "editor-backend-headless" && failures[0].Line == 3 && failures[0].Path == file,
                    $"editor backend headless defect escaped audit: {label}\n{string.Join('\n', failures)}");
            }

            ExpectOne("ui module", "\"ObjectRuntime\", \"UiFramework\"");
            ExpectOne("tool elements", "\"ToolElements\"");
            ExpectOne("window module", "\"PlatformWindow\"");
            ExpectOne("graphics backend", "\"D3D11Graphics\"");
        });
    }
}
