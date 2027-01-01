namespace Rocks.Build;

/// <summary><see cref="NativeIncludeCheck"/>를 환경 변수에서 읽는다(Docs/Design/BuildReuse 10.6절).</summary>
public static class NativeIncludeChecks
{
    /// <summary>환경 변수 이름이다.</summary>
    public const string Variable = "ROCKS_INCLUDE_CHECK";

    /// <summary>환경 변수의 값이다. 없으면 <see cref="NativeIncludeCheck.Shadow"/>다.</summary>
    /// <exception cref="ArgumentException">값이 on, shadow, off가 아니다.</exception>
    public static NativeIncludeCheck FromEnvironment() => Environment.GetEnvironmentVariable(Variable) switch
    {
        null or "" or "shadow" => NativeIncludeCheck.Shadow,
        "on" => NativeIncludeCheck.On,
        "off" => NativeIncludeCheck.Off,
        string value => throw new ArgumentException($"{Variable} must be on, shadow or off (got '{value}').")
    };
}
