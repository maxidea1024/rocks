using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

internal static class ProgramsPolicyReviewTests
{
    public static void Register(TestSuite suite)
    {
        suite.Add("Policy.ProgramsRuntimeWarningsAndFormattingDiscovery", () =>
        {
            using TemporaryDirectory temporary = new();
            const string path = "Programs/Sample/Private/Main.cpp";
            temporary.Write(path, "int main() { return 0; }\n");
            Verify.That(PolicyChecks.NativeSources(temporary.Root).Any(source =>
                Path.GetRelativePath(temporary.Root, source).Replace('\\', '/') == path),
                "formatter source enumeration skipped Programs");
            Verify.Equal(0, PolicyChecks.Runtime(temporary.Root).Count, "clean program rejected");
            Verify.Equal(0, PolicyChecks.SourceWarnings(temporary.Root).Count, "clean program warning rejected");
            temporary.Write(path, "#include <vector>\n");
            Verify.Equal(1, PolicyChecks.Runtime(temporary.Root).Count, "program STL escaped policy");
            temporary.Write(path, "#pragma clang diagnostic ignored \"-Wunused-variable\"\n");
            Verify.Equal(1, PolicyChecks.SourceWarnings(temporary.Root).Count, "program warning suppression escaped policy");
        });
        suite.Add("Policy.ProgramsNativeBackendBoundaries", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Programs/Commandlet/Private/Win64/Main.cpp", "#include <Windows.h>\n");
            temporary.Write("Programs/Sandbox/Private/Win64/Gate.cpp", "#include <Windows.h>\n");
            temporary.Write("Engine/Source/Runtime/PlatformWindow/Private/Win64/Window.cpp", "#include <Windows.h>\n");
            temporary.Write("Engine/Source/Developer/Tool/Private/Mac/Tool.cpp", "#if __APPLE__\n#endif\n");
            // 에디터 모듈도 OS 전용 구현을 Private/<플랫폼>/에 둔다(Docs/Design/RocksStrata 1.3절).
            temporary.Write("Engine/Source/Editor/EditorTool/Private/Win64/Tool.cpp", "#include <Windows.h>\n");
            // 플러그인 모듈도 같은 자리에 둔다(업스케일러 플러그인 — Docs/Design/Renderer 50.7절).
            temporary.Write("Engine/Plugins/Runtime/Vendor/Source/VendorUpscaler/Private/Win64/Api.h", "#include <Windows.h>\n");
            Verify.Equal(0, PolicyChecks.PlatformBoundary(temporary.Root).Count, "native backend entry rejected");
            foreach (string path in new[] {
                "Engine/Source/Runtime/PlatformWindow/Public/Window.h",
                "Engine/Source/Runtime/PlatformWindow/Private/Window.cpp",
                "Engine/Source/Runtime/PlatformWindow/Private/Win64Wrong/Window.cpp",
                "Engine/Source/Editorial/PlatformWindow/Private/Win64/Window.cpp",
                "Engine/Source/Runtime/PlatformWindow/Tests/Private/Win64/Window.cpp",
                "Engine/Plugins/Runtime/Vendor/Source/VendorUpscaler/Private/Api.h",
                "Engine/Plugins/Runtime/Vendor/Source/VendorUpscaler/Private/Win64Wrong/Api.h",
                "Engine/Plugins/Runtime/Vendor/Source/VendorUpscaler/Public/Win64/Api.h",
                "Programs/Commandlet/Private/Win64Wrong/Main.cpp",
                "Programs/Commandlet/Private/Mac/Main.mm",
                "Programs/Commandlet/Private/Common/Main.cpp",
                "Programs/Sandbox/Private/Gate.cpp",
                "Programs/Sandbox/Private/Generic/Gate.cpp",
                "Programs/Sandbox/Private/Win64Wrong/Gate.cpp",
                "Programs/Sandbox/WindowTests/Win64/Gate.cpp",
                // SH0 도구 스파이크는 지웠다(SH1e) — 예외도 없다.
                "Programs/ShaderToolSpike/Private/Win64/Probe.cpp",
                "Programs/CommandletWrong/Private/Win64/Main.cpp",
                "Programs/Other/Private/Win64/Main.cpp",
                // 테스트 소스는 STL 정책 밖이지만 플랫폼 경계는 그대로 적용된다.
                "Core/Source/Runtime/Core/Tests/Private/Win64/Main.cpp" })
            {
                temporary.Write(path, "#include <Windows.h>\n");
                var failures = PolicyChecks.PlatformBoundary(temporary.Root);
                Verify.Equal(1, failures.Count, "lookalike or non-backend platform dependency accepted: " + path);
                Verify.Equal(path, failures[0].Path, "wrong platform violation path");
                File.Delete(temporary.FilePath(path));
            }
        });
        suite.Add("Evidence.ProgramsChangesInvalidateSnapshot", () =>
        {
            using TemporaryDirectory temporary = new();
            temporary.Write("Programs/Commandlet/Private/Common/Main.cpp", "before\n");
            var before = SourceSnapshot.Capture(temporary.Root);
            temporary.Write("Programs/Commandlet/Private/Common/Main.cpp", "after\n");
            var after = SourceSnapshot.Capture(temporary.Root);
            Verify.That(before != after, "program source mutation escaped snapshot");
            File.Delete(temporary.FilePath("Programs/Commandlet/Private/Common/Main.cpp"));
            Verify.That(after != SourceSnapshot.Capture(temporary.Root), "program source removal escaped snapshot");
        });
    }
}
