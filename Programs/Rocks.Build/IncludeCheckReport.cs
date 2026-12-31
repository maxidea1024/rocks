using System.Collections.Concurrent;

namespace Rocks.Build;

/// <summary>
/// 빌드 하나에서 새 include 판정을 지금 판정과 견준 결과다(Docs/Design/BuildReuse 10.6절). <see cref="Differences"/>가 하나라도 있으면 새 판정을 믿을 수
/// 없다는 뜻이다. 여러 스레드가 함께 적는다.
/// </summary>
public sealed class IncludeCheckReport
{
    private readonly ConcurrentDictionary<string, bool> compared = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, bool> adopted = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, long> confirmed = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, string> differences = new(StringComparer.Ordinal);

    private readonly ConcurrentDictionary<string, string> stricter = new(StringComparer.Ordinal);

    /// <summary>
    /// 새 판정을 셈한 액션의 수다. 출력이나 연 파일이 바뀌어 어차피 다시 도는 액션과 새 값이 없는 옛 기록은 들지 않는다. 0이면 이 빌드는 새 판정에 대해 아무것도 말해
    /// 주지 않는다.
    /// </summary>
    public int Compared => compared.Count;

    /// <summary>새 값이 없는 옛 기록이라 이번에는 견주지 못하고 지금 상태를 적어 둔 액션의 수다. 다음 빌드부터 견준다.</summary>
    public int Adopted => adopted.Count;

    /// <summary>
    /// 새 판정으로는 다시 쓸 수 있던 액션 가운데, 다시 돌려 보니 연 파일과 내용이 옛것과 같던 것의 수다. 새 판정을 켜면 줄어드는 실행이다.
    /// </summary>
    public int Avoidable => confirmed.Count;

    /// <summary><see cref="Avoidable"/>한 액션이 도는 데 쓴 시간의 합이다(ms).</summary>
    public long AvoidableMilliseconds => confirmed.Values.Sum();

    /// <summary>새 판정은 다시 쓰라고 했지만 다시 돌려 보니 연 파일이나 답이 달랐던 액션과 처음 다른 것이다. 비어 있어야 한다.</summary>
    public IReadOnlyDictionary<string, string> Differences => differences;

    /// <summary>지금 판정은 다시 쓰는데 새 판정은 다시 돌리라고 한 액션과 이유다.</summary>
    public IReadOnlyDictionary<string, string> Stricter => stricter;

    internal void Compare(string id) => compared[id] = true;

    internal void Adopt(string id) => adopted[id] = true;

    internal void Confirm(string id, long milliseconds) => confirmed[id] = milliseconds;

    internal void Differ(string id, string what) => differences[id] = what;

    internal void Strict(string id, string reason) => stricter[id] = reason;

    // actions는 견줄 수 있는 종류의 액션 수다.
    internal string Summary(NativeIncludeCheck mode, int actions) => $"Include check ({mode.ToString().ToLowerInvariant()}): compared={Compared} of {actions}; " +
        $"avoidable={Avoidable} ({AvoidableMilliseconds / 1000.0:F1} s of compiling); wrong={differences.Count}; stricter={stricter.Count}" +
        (Adopted == 0 ? "" : $"; {Adopted} older records had no include results and are compared from the next build") +
        (Compared == 0 && Adopted == 0 ? "; nothing was compared because every action had to run" : "");
}
