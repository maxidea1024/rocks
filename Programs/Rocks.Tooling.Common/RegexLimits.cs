namespace Rocks.Tooling.Common;

/// <summary>빌드 도구가 쓰는 정규식의 제한 시간이다.</summary>
public static class RegexLimits
{
    // 끝나지 않는 되추적만 막으면 된다. .NET은 CPU 시간이 아니라 실제 경과 시간을 재므로, 짧게 두면 다른 빌드가 CPU를 채운 동안 멀쩡한 입력이
    // 실패한다.
    private const int MatchTimeoutSeconds = 30;

    /// <summary>정규식 하나를 맞추는 데 허용하는 가장 긴 실제 경과 시간이다.</summary>
    public static readonly TimeSpan MatchTimeout = TimeSpan.FromSeconds(MatchTimeoutSeconds);
}
