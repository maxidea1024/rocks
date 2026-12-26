using System.Text;

namespace Rocks.Tooling.Checks;

/// <summary>
/// 다른 생성기가 쓰는 Unicode 속성이다: 정준 분해(NFD)·결합 부류·Script·Unified_Ideograph. .NET의 판과 무관하게 저장소의 UCD
/// (<see cref="UnicodeTables"/>와 같은 원본)를 읽는다.
/// <para>사용 예: <c>int[] points = UnicodeProperties.Load(root).Decompose([0x00E9]);</c></para>
/// </summary>
public sealed class UnicodeProperties
{
    private const int HangulSyllableBase = 0xAC00;
    private const int HangulLeadBase = 0x1100;
    private const int HangulVowelBase = 0x1161;
    private const int HangulTrailBase = 0x11A7;
    private const int HangulVowelCount = 21;
    private const int HangulTrailCount = 28;
    private const int HangulBlockCount = HangulVowelCount * HangulTrailCount;
    private const int HangulSyllableCount = 19 * HangulBlockCount;

    private readonly byte[] _combiningClass;
    private readonly IReadOnlyDictionary<int, int[]> _decomposition;
    private readonly byte[] _script;
    private readonly IReadOnlyList<string> _scriptCodes;
    private readonly bool[] _unifiedIdeograph;

    internal UnicodeProperties(byte[] combiningClass, IReadOnlyDictionary<int, int[]> decomposition, byte[] script,
        IReadOnlyList<string> scriptCodes, bool[] unifiedIdeograph)
    {
        _combiningClass = combiningClass;
        _decomposition = decomposition;
        _script = script;
        _scriptCodes = scriptCodes;
        _unifiedIdeograph = unifiedIdeograph;
    }

    /// <summary>저장소의 UCD를 읽는다. 원본이 계약과 다르면 <see cref="FormatException"/>이다.</summary>
    public static UnicodeProperties Load(string root) => UnicodeTables.LoadProperties(root);

    public int CombiningClass(int point) => _combiningClass[point];

    /// <summary>ISO 15924 코드다(배정되지 않았으면 <c>Zzzz</c>).</summary>
    public string Script(int point) => _scriptCodes[_script[point]];

    public bool IsUnifiedIdeograph(int point) => _unifiedIdeograph[point];

    public static bool IsHangulSyllable(int point) => point >= HangulSyllableBase && point < HangulSyllableBase + HangulSyllableCount;

    /// <summary>points의 NFD다(정준 분해와 결합 부호 정렬).</summary>
    public int[] Decompose(IReadOnlyList<int> points)
    {
        var result = new List<int>(points.Count);
        foreach (int point in points)
        {
            Append(point, result);
        }

        // 결합 부류가 있는 글자를 앞 글자와 견주어 안정 정렬한다(UAX #15 정준 순서).
        for (int index = 1; index < result.Count; ++index)
        {
            int current = _combiningClass[result[index]];
            for (int at = index; current != 0 && at > 0 && _combiningClass[result[at - 1]] > current; --at)
            {
                (result[at - 1], result[at]) = (result[at], result[at - 1]);
            }
        }

        return result.ToArray();
    }

    /// <summary>문자열의 NFD 코드 포인트다.</summary>
    public int[] Decompose(string text) => Decompose(text.EnumerateRunes().Select(rune => rune.Value).ToArray());

    private void Append(int point, List<int> result)
    {
        if (IsHangulSyllable(point))
        {
            int offset = point - HangulSyllableBase;
            result.Add(HangulLeadBase + offset / HangulBlockCount);
            result.Add(HangulVowelBase + offset % HangulBlockCount / HangulTrailCount);
            if (offset % HangulTrailCount != 0)
            {
                result.Add(HangulTrailBase + offset % HangulTrailCount);
            }

            return;
        }

        if (!_decomposition.TryGetValue(point, out int[]? mapping))
        {
            result.Add(point);
            return;
        }

        foreach (int part in mapping)
        {
            Append(part, result);
        }
    }
}
