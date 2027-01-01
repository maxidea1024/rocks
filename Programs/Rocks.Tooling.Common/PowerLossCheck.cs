namespace Rocks.Tooling.Common;

/// <summary>
/// 기록 파일을 읽을 때, 전원이 끊겨 내용이 사라졌을 수 있는 파일의 항목을 가린다(Docs/Design/UnityBuildPch.ko.md 4.7절). 전원이 갑자기 끊기면 막 쓴 파일은
/// 크기와 시각은 맞고 내용은 0인 채 남을 수 있어, 정체가 같아도 내용이 같다고 볼 수 없다. 모든 때는 UTC ticks다.
/// 사용 예: <c>var check = PowerLossCheck.Since(file.SavedAt, file.BootedAt); if (check.Doubts(entry.RecordedAt)) { /* 내용을 다시 해시한다 */ }</c>
/// </summary>
/// <param name="savedAt">기록 파일을 저장한 때다. 적히지 않은 옛 기록은 0이다.</param>
/// <param name="savedBoot">저장할 때의 <see cref="BootTime"/>이다. 적히지 않은 기록은 0이다.</param>
/// <param name="bootedAt">지금의 <see cref="BootTime"/>이다.</param>
public readonly struct PowerLossCheck(long savedAt, long savedBoot, long bootedAt)
{
    // 저장하기 전 이 시간 안에 기록한 파일은 저장할 때 아직 디스크에 내려가지 않았을 수 있다.
    private static readonly long Unwritten = TimeSpan.FromMinutes(10).Ticks;

    // 켠 때는 지금 시각에서 가동 시간을 뺀 값이라, 시계를 조금 고쳐도 이만큼은 달라질 수 있다.
    private static readonly long ClockTolerance = TimeSpan.FromMinutes(5).Ticks;

    /// <summary>이 PC를 켠 때다. 기록 파일을 저장할 때 함께 적는다.</summary>
    public static long BootTime => DateTime.UtcNow.Ticks - TimeSpan.FromMilliseconds(Environment.TickCount64).Ticks;

    // 켠 때가 저장한 때보다 늦거나, 저장할 때 적은 켠 때와 다르면 그사이에 다시 켠 것이다. 뒤의 것은 다시 켠 뒤 시계가 뒤로 고쳐진 PC에서 필요하다.
    private bool Restarted => bootedAt > savedAt || (savedBoot != 0 && Math.Abs(bootedAt - savedBoot) > ClockTolerance);

    /// <summary>지금 켜져 있는 이 PC의 판정이다.</summary>
    public static PowerLossCheck Since(long savedAt, long savedBoot) => new(savedAt, savedBoot, BootTime);

    /// <summary>
    /// 저장한 뒤에 PC를 켰고, 그 항목(<paramref name="recordedAt"/>은 해시를 잰 때)이 저장 직전의 것인가다. 때가 적히지 않은(0) 옛 항목은 거짓이다.
    /// </summary>
    public bool Doubts(long recordedAt) => savedAt != 0 && recordedAt != 0 && Restarted && recordedAt > savedAt - Unwritten;
}
