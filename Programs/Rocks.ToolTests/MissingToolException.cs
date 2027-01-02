namespace Rocks.ToolTests;

/// <summary>
/// 시험에 필요한 바깥 프로그램이 이 컴퓨터에 없을 때 시험이 던진다. 그 시험은 통과가 아니다: 실행은 종료 코드 1로 끝난다. 같은 프로그램이 없어 확인하지 못한
/// 시험이 여럿이어도 <see cref="TestSuite"/>가 까닭과 설치 방법을 끝에 한 번만 알린다(Docs/Design/CrashHandlingAndLaunch.ko.md 17절).
/// </summary>
/// <param name="tool">프로그램 이름이다(예: <c>cdb.exe</c>).</param>
/// <param name="remedy">어디를 찾았고 어떻게 설치하는지 알리는 영어 문장이다.</param>
internal sealed class MissingToolException(string tool, string remedy) : Exception($"{tool} was not found. {remedy}")
{
    public string Tool { get; } = tool;
}
