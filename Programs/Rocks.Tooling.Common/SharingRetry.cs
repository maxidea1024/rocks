namespace Rocks.Tooling.Common;

/// <summary>
/// 다른 프로그램(IDE, 문법 검사)이 흔히 읽는 파일을 바꿀 때 쓰는 짧은 재시도다(Docs/Design/ClangVersionSupport.ko.md 개정 15). 다른 프로세스가 파일을 삭제 공유
/// 없이 열고 있어 생기는 Windows 공유 위반일 때만 <see cref="Delay"/>를 쉬고 다시 한다. 모두 <see cref="Attempts"/>번 하고도 안 되면 파일 이름을 밝힌
/// IOException이다. 다른 오류는 재시도하지 않고 그대로 낸다. 사용 예:
/// <code>
/// SharingRetry.Run(path, () => FileReplace.Move(temporary, path));
/// </code>
/// </summary>
public static class SharingRetry
{
    // ERROR_SHARING_VIOLATION의 HRESULT다.
    private const int SharingViolation = unchecked((int)0x80070020);

    /// <summary>처음 시도를 포함한 횟수다.</summary>
    public const int Attempts = 20;

    /// <summary>시도 사이에 쉬는 시간이다. 읽는 프로그램이 파일 하나를 읽고 닫을 만큼이고, 모두 합쳐도 2초를 넘지 않는다.</summary>
    public static readonly TimeSpan Delay = TimeSpan.FromMilliseconds(100);

    /// <summary>path를 다루는 action을 한다. action은 실패하면 아무것도 바꾸지 않아 다시 할 수 있어야 한다.</summary>
    public static void Run(string path, Action action) => Run(path, action, Thread.Sleep);

    /// <summary>쉬는 방법(wait)을 받는다. 시험이 시간을 기다리지 않고 파일을 놓는 때를 정한다.</summary>
    public static void Run(string path, Action action, Action<TimeSpan> wait)
    {
        for (int attempt = 1; ; ++attempt)
        {
            try
            {
                action();
                return;
            }
            catch (IOException error) when (error.HResult == SharingViolation && attempt < Attempts)
            {
                wait(Delay);
            }
            catch (IOException error) when (error.HResult == SharingViolation)
            {
                throw new IOException($"{path} is still open in another process after {Attempts} attempts. Next: close the program that reads it, then run " +
                    $"the command again. {error.Message}", error)
                {
                    HResult = error.HResult,
                };
            }
        }
    }
}
