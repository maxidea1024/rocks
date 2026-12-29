using System.Collections;

namespace Rocks.Build;

/// <summary>
/// 앞부분을 다른 명령과 함께 쓰는 인자 목록이다. 한 모듈의 번역 단위는 앞부분(프로필·타깃 인자·include)이 모두 같고 끝의 몇 개만 다르다.
/// include가 수백 개라 명령마다 배열을 만들면 계획을 여럿 드는 IDE 프로젝트 생성이 인자 목록만으로 수 GB를 쓴다. 읽는 쪽에는 이어 붙인
/// 목록 하나로 보인다.
/// </summary>
/// <param name="common">여러 명령이 함께 쓰는 앞부분이다. 만든 뒤 바꾸지 않는다. 같은 앞부분은 같은 객체라 읽는 쪽이 객체로 메모할 수 있다.</param>
/// <param name="own">이 명령만의 뒷부분이다.</param>
internal sealed class SharedArguments(IReadOnlyList<string> common, IReadOnlyList<string> own) : IReadOnlyList<string>
{
    /// <summary>여러 명령이 함께 쓰는 앞부분이다.</summary>
    public IReadOnlyList<string> Common { get; } = common;

    /// <summary>이 명령만의 뒷부분이다.</summary>
    public IReadOnlyList<string> Own { get; } = own;

    public int Count => Common.Count + Own.Count;

    public string this[int index] => index < Common.Count ? Common[index] : Own[index - Common.Count];

    public IEnumerator<string> GetEnumerator()
    {
        foreach (string argument in Common)
        {
            yield return argument;
        }

        foreach (string argument in Own)
        {
            yield return argument;
        }
    }

    IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
}
