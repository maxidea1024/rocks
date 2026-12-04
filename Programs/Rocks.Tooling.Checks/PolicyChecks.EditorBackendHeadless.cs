using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

public static partial class PolicyChecks
{
    // 창·장치 없이 도는 에디터 편집 기반 모듈의 빌드 규칙이다(Docs/Design/RocksStrata 4.3절 — EditorBackend는 UI 없이 돈다:
    // commandlet과 EditorTests가 창·렌더 없이 Transaction·명령·문서를 쓴다).
    private static readonly string[] HeadlessEditorModuleRules =
    [
        "Engine/Source/Editor/EditorBackend/EditorBackend.Build.cs",
    ];

    // 의존 목록의 UI·창·그래픽 backend 모듈 이름(문자열 리터럴)이다. Graphics·RenderBase는 막지 않는다(WorldIntegration이 공개
    // 의존으로 가져온다 — 형식만 닿고 장치를 만들지 않는다).
    private static readonly Regex HeadlessForbiddenModule = Pattern(
        "\"(?:Ui[A-Za-z]*|PlatformWindow|D3D11Graphics|D3D12Graphics|VulkanGraphics|OpenGLGraphics|MetalGraphics|ToolElements)\"");

    private const string EditorBackendHeadlessRule = "editor-backend-headless";

    /// <summary>
    /// 에디터 편집 기반 모듈이 UI·창·그래픽 backend 모듈에 의존하지 않는지 본다(rule id editor-backend-headless, RocksStrata 4.3절). 의존 목록은
    /// 문자열이므로 주석만 지우고 찾는다(설명 주석에 모듈 이름을 적는 것은 허용).
    /// </summary>
    public static IReadOnlyList<CheckFailure> EditorBackendHeadless(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string rules in HeadlessEditorModuleRules)
        {
            string path = Path.Combine(root, rules);
            if (!File.Exists(path))
            {
                continue;
            }

            int line = 0;
            foreach (string text in File.ReadAllText(path, StrictUtf8).Split('\n'))
            {
                ++line;
                string code = text.Contains("//", StringComparison.Ordinal) ? text[..text.IndexOf("//", StringComparison.Ordinal)] : text;
                if (HeadlessForbiddenModule.IsMatch(code))
                {
                    failures.Add(new(rules, line, EditorBackendHeadlessRule,
                        "EditorBackend runs without UI, windows or graphics devices; do not depend on Ui*, ToolElements, PlatformWindow or a graphics " +
                        "backend module (Docs/Design/RocksStrata 4.3)"));
                }
            }
        }

        return failures;
    }
}
