namespace Rocks.Tooling.Common;

/// <summary>
/// 엔진 셰이더 소스 트리가 <c>/ThirdParty/&lt;이름&gt;</c>으로 mount하는 서드파티 셰이더 디렉터리다(Docs/Design/ShaderSystem 11절 SC2,
/// Docs/Design/Renderer 50.6절 UP2a). C++ 표 <c>EngineThirdPartyShaderDirectories</c>
/// (<c>Engine/Source/Developer/ShaderCompiler/Public/ShaderCompiler/ShaderSourceTree.h</c>)와 같은 목록이어야 하고, policy가 둘을 맞춰 본다.
/// <list type="bullet">
/// <item>경로는 엔진 폴더(<c>Engine/</c>) 기준 상대 경로이며 '/'로 구분한다.</item>
/// <item>SDK 패키징과 엔진 쿠킹 배치는 <c>Engine/Shaders</c>와 함께 이 디렉터리를 같은 상대 경로로 복사한다(실행 중 mount가 엔진 폴더 기준으로 찾는다).</item>
/// </list>
/// 사용 예: <c>foreach (string directory in EngineThirdPartyShaderSources.Directories) { Copy(Path.Combine(engine, directory), ...); }</c>.
/// </summary>
public static class EngineThirdPartyShaderSources
{
    /// <summary>엔진 폴더 기준 서드파티 셰이더 디렉터리 목록이다(C++ 표와 같은 순서).</summary>
    public static readonly IReadOnlyList<string> Directories =
    [
        "Source/ThirdParty/FidelityFX/fidelityfx-sdk-v2.4.0/Kits/FidelityFX",
        "Source/ThirdParty/FidelityFXFrameGeneration/fidelityfx-sdk-v1.1.4/sdk/include/FidelityFX/gpu"
    ];
}
