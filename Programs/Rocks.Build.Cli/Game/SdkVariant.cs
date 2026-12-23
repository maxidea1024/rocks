namespace Rocks.Build.Cli;

/// <summary>
/// 설치 SDK가 구성마다 싣는 엔진 라이브러리 묶음이다(Docs/Design/BuildTargets BD5). 타깃 매크로 조합과 링크 방식이 다르면 라이브러리를 섞을 수
/// 없으므로 묶음을 나눈다.
/// <list type="bullet">
/// <item>Game: <c>Monolithic</c>, Game 매크로 조합. 늘 있고 <c>Configurations/&lt;구성&gt;/</c> 바로 아래에 둔다.</item>
/// <item>Editor: <c>Modular</c>, Editor 매크로 조합. Rocks Strata와 엔진 공유 라이브러리다(Docs/Design/RocksStrata 30.4절).</item>
/// <item>Server: <c>Monolithic</c>, <c>ROCKS_WITH_CLIENT_CODE=0</c>. 전용 서버 타깃이 링크한다(Docs/Design/BuildTargets 3.7절).</item>
/// </list>
/// </summary>
internal enum SdkVariant
{
    Game,
    Editor,
    Server
}
