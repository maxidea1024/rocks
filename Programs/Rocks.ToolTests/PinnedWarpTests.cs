using System.Text.Json.Nodes;
using Rocks.Tooling.Checks;
using Rocks.Tooling.Common;

namespace Rocks.ToolTests;

// 시험용 소프트웨어 장치(Docs/Design/PinnedWarp.ko.md)의 생성 원문과 정책 pinned-warp-use의 양성·음성 대조다.
internal static class PinnedWarpTests
{
    private const string Manifest = ThirdPartyManifest.EngineThirdPartyRoot + "/" + PinnedWarpSource.Library + "/ThirdParty.json";

    public static void Register(TestSuite suite, Options options)
    {
        suite.Add("PinnedWarp.RepositoryManifest", () => RepositoryManifest(options.Root));
        suite.Add("PinnedWarp.SourceControls", () => SourceControls(options.Root));
        suite.Add("Policy.RepositoryPinnedWarpUse", () => NoFailures(PolicyChecks.PinnedWarpUse(options.Root)));
        suite.Add("Policy.PinnedWarpUseControls", UseControls);
    }

    // 저장소의 manifest: 배포물에 들어가는 역할이 없고, 생성 원문이 판·저장소 폴더·크기를 담는다. Windows가 아닌 대상에는 파일이 없다.
    private static void RepositoryManifest(string root)
    {
        ThirdPartyManifest manifest = ThirdPartyManifest.Read(Path.Combine(root, ThirdPartyManifest.EngineThirdPartyRoot, PinnedWarpSource.Library));
        ThirdPartyHost host = manifest.Binary!.Host("windows-x64");
        Verify.That(manifest.Binary.Origin == ThirdPartyBinaryOrigin.Package && !manifest.IsShaderTool &&
                    host.Files.All(file => file.Role is ThirdPartyFileRole.Test or ThirdPartyFileRole.Notice),
            "the pinned WARP must not have a role that is packaged");
        ThirdPartyHostFile library = host.Files.Single(file => file.Role == ThirdPartyFileRole.Test);
        string source = PinnedWarpSource.Generate(root, "windows-x64");
        foreach (string expected in new[] { $"return \"{manifest.Version}\";", $"\"{host.StoreKey}\"", "\"d3d10warp.dll\"", $"{library.Size}u", "return &File;" })
        {
            Verify.That(source.Contains(expected, StringComparison.Ordinal), $"the generated source has no {expected}:\n{source}");
        }

        foreach (string? other in new[] { null, "macos-arm64" })
        {
            string empty = PinnedWarpSource.Generate(root, other);
            Verify.That(empty.Contains("return nullptr;", StringComparison.Ordinal) && !empty.Contains("StoredFile File{", StringComparison.Ordinal),
                $"a target without a pinned file ({other ?? "none"}) must return null:\n{empty}");
        }
    }

    // blake3가 없거나 시험용 파일이 하나가 아니면 생성이 실패한다.
    private static void SourceControls(string root)
    {
        using TemporaryDirectory fixture = new();
        string text = File.ReadAllText(Path.Combine(root, Manifest));
        void Fails(string label, Action<JsonArray> change)
        {
            JsonNode manifest = JsonNode.Parse(text)!;
            change(manifest["hosts"]!["windows-x64"]!["files"]!.AsArray());
            fixture.Write(Manifest, manifest.ToJsonString());
            string message = "no error";
            try
            {
                PinnedWarpSource.Generate(fixture.Root, "windows-x64");
            }
            catch (FormatException error)
            {
                message = error.Message;
            }

            Verify.That(message.Contains(label, StringComparison.Ordinal), $"expected '{label}': {message}");
        }

        fixture.Write(Manifest, text);
        Verify.Equal(PinnedWarpSource.Generate(root, "windows-x64"), PinnedWarpSource.Generate(fixture.Root, "windows-x64"), "same manifest, same source");
        Fails("record-blake3", files => files[0]!.AsObject().Remove("blake3"));
        Fails("exactly one test file", files => files[0]!["role"] = "notice");
        Fails("exactly one test file", files => files[1]!["role"] = "test");
    }

    private static void UseControls()
    {
        using TemporaryDirectory temporary = new();
        const string include = "#include <PinnedWarp/PinnedWarp.h>\n";
        const string dependency = "PrivateDependencies = [\"PinnedWarp\"];\n";

        // 양성 대조: 모듈 자신, 시험 프로그램, Developer 모듈의 시험. 주석과 이름이 비슷한 것은 보지 않는다.
        temporary.Write("Engine/Source/Developer/PinnedWarp/PinnedWarp.Build.cs", "ModuleName => \"PinnedWarp\"; Library(\"Direct3DWarp\");\n");
        temporary.Write("Engine/Source/Developer/PinnedWarp/Private/PinnedWarp.cpp", include);
        temporary.Write("Programs/FoundationTests/FoundationTests.Build.cs", dependency);
        temporary.Write("Programs/Sandbox/Sandbox.Build.cs", dependency);
        temporary.Write("Programs/Sandbox/Private/PinnedWarpDevice.cpp", include);
        temporary.Write("Engine/Source/Developer/Ignis/Tests/Harness.cpp", include);
        temporary.Write("Engine/Source/Runtime/D3D12Graphics/Private/Device.cpp", "// #include <PinnedWarp/PinnedWarp.h>\n#include <PinnedWarpNotes/Notes.h>\n");
        temporary.Write("Engine/Source/Runtime/D3D12Graphics/D3D12Graphics.Build.cs", "// never \"PinnedWarp\" here\n");
        NoFailures(PolicyChecks.PinnedWarpUse(temporary.Root));

        foreach ((string file, string content) in new[]
        {
            ("Engine/Source/Runtime/Renderer/Renderer.Build.cs", dependency),
            ("Engine/Source/Developer/Ignis/Ignis.Build.cs", dependency),
            ("Programs/Launch/Launch.Build.cs", dependency),
            ("Engine/Plugins/Runtime/Paint/Source/Paint/Paint.Build.cs", dependency),
            ("Templates/Game/Source/Game/Game.Build.cs", dependency),
            // 외부 라이브러리 이름은 시험 프로그램의 규칙도 적지 않는다.
            ("Programs/Sandbox/Other.Build.cs", "RedistributableFiles = Files(\"Direct3DWarp\");\n"),
            ("Engine/Source/Runtime/D3D12Graphics/Private/Load.cpp", include),
            ("Engine/Source/Runtime/D3D12Graphics/Tests/Load.cpp", include),
            ("Engine/Source/Developer/Ignis/Private/Load.cpp", include)
        })
        {
            temporary.Write(file, "// first line\n" + content);
            IReadOnlyList<CheckFailure> failures = PolicyChecks.PinnedWarpUse(temporary.Root);
            Verify.That(failures.Count == 1 && failures[0].Path == file && failures[0].Line == 2 && failures[0].Rule == "pinned-warp-use",
                $"{file} escaped or over-reported: {string.Join('\n', failures)}");
            File.Delete(temporary.FilePath(file));
        }
    }

    private static void NoFailures(IReadOnlyList<CheckFailure> failures) => Verify.That(failures.Count == 0, string.Join('\n', failures));
}
