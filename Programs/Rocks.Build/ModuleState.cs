namespace Rocks.Build;

/// <summary>
/// 번역 단위 하나가 다른 모듈에서 받은 것 가운데 결과에 영향을 줄 수 있는 것이다(Docs/Design/BuildReuse 11.6절). <see cref="IncludeState"/>에 들고, 다음
/// 빌드가 <see cref="ModuleCheck.Difference"/>로 지금과 견준다.
/// </summary>
/// <param name="Macros">연 파일이 쓰는 API 매크로와 그때의 값이다. 정의 헤더에 없던 이름은 null이다.</param>
/// <param name="Pieces">이어 붙여 API 매크로의 이름을 만들 수 있는 조각이다(<see cref="ApiMacroUse.Pieces"/>). 그때 만들 수 있던 이름은 <paramref name="Macros"/>에 있다.</param>
/// <param name="Folders">연 파일이나 경쟁 파일을 품은 include 디렉터리다. 인자의 철자와 순서 그대로다.</param>
internal sealed record ModuleState(IReadOnlyDictionary<string, string?> Macros, IReadOnlyList<string> Pieces, IReadOnlyList<string> Folders);
