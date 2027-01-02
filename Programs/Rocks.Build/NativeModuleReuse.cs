namespace Rocks.Build;

/// <summary>
/// 모듈이 늘거나 줄어 다른 모듈의 API 매크로와 include 디렉터리만 바뀐 컴파일을 다시 쓰는 방식이다(Docs/Design/BuildReuse 11.7절 — 환경 변수
/// <c>ROCKS_MODULE_REUSE</c>). <see cref="NativeIncludeCheck.On"/>인 빌드에서만 뜻이 있다.
/// </summary>
public enum NativeModuleReuse
{
    /// <summary>다시 컴파일한다.</summary>
    Off,

    /// <summary>다시 컴파일하고, 새 판정이 다시 쓰라고 한 것의 object가 정말 같은지 견준다.</summary>
    Shadow,

    /// <summary>그 번역 단위가 쓰는 매크로와 여는 파일이 그대로면 다시 쓴다.</summary>
    On
}

/// <summary><see cref="NativeModuleReuse"/>를 환경 변수에서 읽는다.</summary>
public static class NativeModuleReuses
{
    /// <summary>환경 변수 이름이다.</summary>
    public const string Variable = "ROCKS_MODULE_REUSE";

    /// <summary>환경 변수의 값이다. 없으면 <see cref="NativeModuleReuse.Shadow"/>다.</summary>
    /// <exception cref="ArgumentException">값이 on, shadow, off가 아니다.</exception>
    public static NativeModuleReuse FromEnvironment() => Environment.GetEnvironmentVariable(Variable) switch
    {
        null or "" or "shadow" => NativeModuleReuse.Shadow,
        "on" => NativeModuleReuse.On,
        "off" => NativeModuleReuse.Off,
        string value => throw new ArgumentException($"{Variable} must be on, shadow or off (got '{value}').")
    };
}
