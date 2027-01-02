using System.Collections.Frozen;

namespace Rocks.Build;

/// <summary>
/// 번역 단위 하나를 컴파일할 때의 include 상태다(Docs/Design/BuildReuse 10.5절). <c>native-cache.json</c>의 액션 기록에 들고, 다음 빌드가
/// <see cref="IncludeCheck.Difference"/>로 지금과 견준다.
/// </summary>
/// <param name="ParentSteps">의존 파일의 철자 맨 앞에 이어진 <c>..</c>의 최댓값이다.</param>
/// <param name="Rivals">그때 이미 있던 경쟁 파일이다. 여기 없는 경쟁 파일이 보이면 새로 생긴 것이다.</param>
/// <param name="Asked"><c>__has_include</c>로 물은 이름과 그때 찾는 자리에 있던 파일이다.</param>
/// <param name="Names">경쟁 파일만으로 알 수 없는 번역 단위에서 함께 보는 모든 파일 이름의 해시다. 그럴 필요가 없으면 null이다.</param>
/// <param name="Reason"><paramref name="Names"/>를 보는 이유다.</param>
/// <param name="Modules">다른 모듈에서 받은 것의 상태다(11장). 옛 기록과 그 판정을 끈 빌드의 기록에는 없다.</param>
internal sealed record IncludeState(int ParentSteps, IReadOnlyList<string> Rivals, IReadOnlyDictionary<string, IReadOnlyList<string>> Asked, string? Names = null,
    string? Reason = null, ModuleState? Modules = null)
{
    /// <summary>도는 중에 파일이 바뀌었거나 읽지 못해 상태를 알 수 없다는 <see cref="Names"/> 값이다. 어느 상태와도 같지 않으므로 다음 빌드가 다시 컴파일한다.</summary>
    public const string Unknown = "unknown";

    /// <summary>알 수 없는 상태다(<see cref="Unknown"/>).</summary>
    public static IncludeState Unreadable(string reason) => new(0, [], FrozenDictionary<string, IReadOnlyList<string>>.Empty, Unknown, reason);
}
