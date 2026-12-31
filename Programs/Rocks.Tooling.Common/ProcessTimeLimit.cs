namespace Rocks.Tooling.Common;

/// <summary>
/// 일하는 중인 프로세스는 기준 시간을 넘겨도 끊지 않는 시간 제한이다(Docs/Design/UnityBuildPch.ko.md 13.1절). 바쁜 PC에서 CPU나 디스크를 기다리느라 늦은
/// 도구와 멈춘 도구를 가른다. 기준 시간이 지난 뒤 프로세스와 그 자식들의 자원 사용을 보고 <see cref="ProcessWatch"/>가 정한다. 자원을 재지 못하는
/// 호스트(Windows 밖)에서는 기준 시간에 끊는다.
/// PC가 잠든 시간은 세지 않는다.
/// 사용 예: <c>new ProcessTimeLimit(TimeSpan.FromMinutes(5), Idle: TimeSpan.FromMinutes(5), Maximum: TimeSpan.FromMinutes(30))</c>
/// </summary>
/// <param name="Base">기준 시간이다. 이 시간까지는 보지 않는다.</param>
/// <param name="Idle">CPU 시간도 입출력 양도 이만큼 그대로면 멈춘 것으로 보고 끊는다.</param>
/// <param name="Maximum">무엇을 하고 있든 끊는 시간이다.</param>
/// <param name="Cpu">기준 시간이 지난 뒤 CPU 시간의 합이 여기에 닿았으면 끊는다. 여러 스레드로 도는 도구는 짧은 동안에도 합이 커지므로 null(보지 않음)로 둔다.</param>
/// <param name="Extended">기준 시간을 넘겨 계속 돌게 될 때 한 번 부른다. 받는 값은 그때까지의 CPU 시간이다.</param>
public sealed record ProcessTimeLimit(TimeSpan Base, TimeSpan Idle, TimeSpan Maximum, TimeSpan? Cpu = null, Action<TimeSpan>? Extended = null)
{
    /// <summary>기준 시간을 넘긴 뒤 자원 사용을 보는 간격이다.</summary>
    public TimeSpan Interval { get; init; } = TimeSpan.FromSeconds(15);
}
