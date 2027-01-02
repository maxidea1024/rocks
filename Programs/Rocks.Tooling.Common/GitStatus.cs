namespace Rocks.Tooling.Common;

/// <summary>
/// <c>git status</c> 항목 하나다. Staged·Unstaged는 상태 두 글자(X·Y)이고 Path는 작업 사본 루트 기준 경로(<c>/</c> 구분)다. OriginalPath는 이름
/// 변경·복사의 원래 경로다(그 밖에는 null).
/// </summary>
public sealed record GitStatusEntry(char Staged, char Unstaged, string Path, string? OriginalPath);

/// <summary>
/// <c>git status --porcelain=v1 -z</c> 출력을 읽는다. <c>-z</c>는 경로를 따옴표로 감싸지 않으므로 공백·한글 경로도 그대로 나온다.
/// 사용 예: <c>foreach (GitStatusEntry entry in GitStatus.Parse(result.StdOut)) { … }</c>
/// </summary>
public static class GitStatus
{
    /// <summary>
    /// 항목을 나온 순서대로 돌려준다. 항목은 <c>XY 경로 NUL</c>이고 이름 변경·복사는 <c>XY 새경로 NUL 원래경로 NUL</c>이다.
    /// </summary>
    /// <exception cref="InvalidDataException">형식이 맞지 않는다.</exception>
    public static IReadOnlyList<GitStatusEntry> Parse(string output)
    {
        var result = new List<GitStatusEntry>();
        string[] entries = output.Split('\0');
        for (int index = 0; index < entries.Length; ++index)
        {
            string entry = entries[index];
            if (entry.Length == 0)
            {
                continue;
            }

            // "XY " 뒤에 경로가 온다(상태 두 글자, 공백 하나).
            const int PathOffset = 3;
            if (entry.Length <= PathOffset || entry[2] != ' ')
            {
                throw new InvalidDataException("Unexpected git status entry: " + entry);
            }

            string? original = null;
            if (entry[0] is 'R' or 'C' || entry[1] is 'R' or 'C')
            {
                // 다음 항목은 원래 경로다.
                ++index;
                original = index < entries.Length && entries[index].Length != 0 ? entries[index]
                    : throw new InvalidDataException("A renamed git status entry has no original path: " + entry);
            }

            result.Add(new(entry[0], entry[1], entry[PathOffset..], original));
        }

        return result;
    }
}
