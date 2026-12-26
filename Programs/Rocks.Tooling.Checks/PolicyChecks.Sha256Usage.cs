using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

// 엔진 내부 콘텐츠 해시는 ContentHash(BLAKE3)다(Docs/Design/ContentHash.ko.md CH5·CH-B5). Core SHA-256 API(Sha256·Sha256Digest·
// Sha256File·HashFileSha256)는 CH5가 남긴 곳에서만 쓴다. 새 코드가 콘텐츠 해시로 SHA-256을 쓰면 이 검사가 거부한다. C# 도구의 .NET
// SHA256(제3자 manifest 대조·SDK 무결성 — CH5 (1)(3))은 대상이 아니다.
public static partial class PolicyChecks
{
    private const string Sha256UsageRule = "sha256-usage";

    // CH5 목록이다(경로 접두 — '/'로 끝나면 폴더, 아니면 파일).
    private static readonly string[] Sha256Users =
    [
        // Core SHA-256 구현·시험, 16진수·SeededHash 공용 틀, 공유 PCH.
        "Core/Source/Runtime/Core/Public/Core/Hash/Sha256.h", "Core/Source/Runtime/Core/Public/Core/Hash/Sha256File.h",
        "Core/Source/Runtime/Core/Public/Core/Hash/TypeHash.h", "Core/Source/Runtime/Core/Public/Core/CoreSharedPch.h",
        "Core/Source/Runtime/Core/Private/Hash/Sha256", "Core/Source/Runtime/Core/Tests/Sha256Tests.cpp",
        "Core/Source/Runtime/Core/Tests/Sha256FileTests.cpp", "Core/Source/Runtime/Core/Tests/SeededHashTests.cpp",
        // (2) Crypto 프로토콜 알고리즘과 콘텐츠 서명 scope.
        "Core/Source/Runtime/Crypto/", "Engine/Source/Runtime/AssetRuntime/Private/ContentSignature.cpp",
        "Engine/Source/Runtime/AssetRuntime/Public/AssetRuntime/ContentSignature.h", "Engine/Source/Runtime/AssetRuntime/Tests/ContentSignatureTests.cpp",
        "Engine/Source/Runtime/EngineAssets/Tests/EngineAssetsTestSupport.", "Programs/Commandlet/Private/Common/ContentSignCommandlet.",
        // (2) 서명 봉투의 서명 scope(콘텐츠 서명 scope와 같은 프로토콜 값)와 Sparks 모듈 묶음의 봉투.
        "Engine/Source/Runtime/AssetRuntime/Private/SignedEnvelope.cpp", "Engine/Source/Runtime/AssetRuntime/Public/AssetRuntime/SignedEnvelope.h",
        "Engine/Source/Runtime/ScriptModules/Private/ScriptModuleSignature.cpp", "Engine/Source/Runtime/ScriptModules/Public/ScriptModules/ScriptModuleSignature.h",
        // (5) Metal system 도구 정체(셰이더 도구 지문의 일부)와 그 복사·시험.
        "Engine/Source/Developer/ShaderToolLoader/Private/MetalToolchain.cpp", "Engine/Source/Developer/ShaderToolLoader/Public/ShaderToolLoader/MetalToolchain.h",
        "Engine/Source/Developer/ShaderToolLoader/Tests/ShaderToolLoaderTests.cpp", "Engine/Source/Developer/ShaderWorker/Private/ShaderWorker.cpp",
        // (6) 외부 모델의 SHA-256 기준 대조 시험.
        "Engine/Source/Runtime/RenderBase/Tests/NoiseTexturesTests.cpp",
        // (7) UE 교환 머티리얼 파라미터 id(FixedParameterId — 인스턴스 override 키).
        "Engine/Plugins/Importers/UnrealExchange/Source/UnrealExchange/Private/ExchangeMaterialGraph.cpp",
        // BLAKE3·SHA-256 처리량 비교 도구.
        "Programs/ContentHashBench/"
    ];

    private static readonly Regex Sha256Api = Pattern("\\b(?:Sha256Digest|Sha256File|HashFileSha256|Sha256)\\b");

    // 따옴표 include는 리터럴 제거가 지우므로 원문에서 따로 본다.
    private static readonly Regex Sha256Include = Pattern("^\\s*#\\s*include\\s*[<\"][^>\"]*\\bSha256");

    /// <summary>
    /// Core SHA-256 API를 쓰는 C++ 파일이 CH5 목록 안에 있는지 본다(주석·문자열 리터럴 안은 보지 않는다, 각괄호·따옴표 include 줄은
    /// 본다). 대상 폴더는 Core·Engine·Programs·Templates·Tools다(Extras는 UE 플러그인).
    /// </summary>
    public static IReadOnlyList<CheckFailure> Sha256Usage(string root)
    {
        List<CheckFailure> failures = [];
        foreach (string path in Files(root, ["Core", "Engine", "Programs", "Templates", "Tools"]))
        {
            string relative = Relative(root, path);
            string extension = Path.GetExtension(path).ToLowerInvariant();
            if (extension is not (".h" or ".cpp" or ".inl" or ".mm") || relative.Contains("/ThirdParty/", StringComparison.Ordinal) ||
                Sha256Users.Any(prefix => relative.StartsWith(prefix, StringComparison.Ordinal)))
            {
                continue;
            }

            string text = File.ReadAllText(path, StrictUtf8);
            if (!text.Contains("Sha256", StringComparison.Ordinal))
            {
                continue;
            }

            var (code, _) = StripCommentsAndLiterals(text);
            string[] lines = text.Split('\n');
            for (int index = 0; index < code.Length; ++index)
            {
                Match use = Sha256Api.Match(code[index]);
                if (!use.Success && index < lines.Length)
                {
                    use = Sha256Include.Match(lines[index]);
                }

                if (use.Success)
                {
                    failures.Add(new(relative, index + 1, Sha256UsageRule,
                        $"'{use.Value}' is the Core SHA-256 API; engine content hashes use ContentHash/ContentHasher (BLAKE3). SHA-256 stays only " +
                        "where Docs/Design/ContentHash.ko.md CH5 keeps it; add the file to PolicyChecks.Sha256Users with that reason"));
                    break;
                }
            }
        }

        return failures;
    }
}
