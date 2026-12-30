namespace Rocks.Build;

/// <summary>
/// 앱 묶음에 들어가 OS가 보여 주는 문구다(앱 이름, 권한 창 이유 — Docs/Design/Localization 6.6절). 빌드 규칙에 <c>Loc</c>으로 적으면
/// <c>text-sync</c>가 코드 문구처럼 모으고, 패키저가 번역을 플랫폼 형식(Android 문자열 자원, iOS <c>InfoPlist.strings</c>)으로 넣는다.
/// <code>
/// using static Rocks.Build.PackageText;
/// AndroidPackage = new AndroidPackage("com.studio.game", DisplayName: Loc("Game.AppName", "My Game", note: "Name under the app icon."))
/// </code>
/// </summary>
/// <param name="Key">문구 키다(<c>영역.이름</c> — Localization 4.3절).</param>
/// <param name="Source">영어 원문이다. 서식 인자가 없는 글자다(<c>{</c>·<c>}</c>를 쓸 수 없다 — 입력 검증 오류).</param>
/// <param name="MaxChars">번역의 글자 수 한도다(0은 없음). 넘는 번역은 묶기를 멈춘다.</param>
public sealed record PackageText(string Key, string Source, uint MaxChars = 0)
{
    /// <summary>
    /// 문구 하나를 선언한다. 인자는 모두 리터럴이어야 한다(<c>text-sync</c>가 소스 글자를 읽는다). <paramref name="note"/>는 번역자에게 보이는
    /// 설명(도구만 쓴다), <paramref name="maxChars"/>는 번역의 글자 수 한도(0은 없음)다. 생성자로 만든 문구는 <c>text-sync</c>가 모으지
    /// 못하므로 이 함수를 쓴다.
    /// </summary>
    public static PackageText Loc(string key, string source, string note = "", uint maxChars = 0)
    {
        _ = note;
        return new PackageText(key, source, maxChars);
    }
}
