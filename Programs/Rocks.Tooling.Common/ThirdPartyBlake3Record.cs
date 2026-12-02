using System.Text.RegularExpressions;

namespace Rocks.Tooling.Common;

/// <summary>
/// binary manifest(<c>ThirdParty.json</c>) 원문의 <c>hosts</c> 파일 항목에 <c>blake3</c> 칸을 넣는다(Docs/Design/ContentHash.ko.md 4.1.3절).
/// <list type="bullet">
/// <item>입력은 파일 SHA-256 → BLAKE3 대응이다. BLAKE3는 내용의 함수이므로 같은 SHA-256 항목은 모두 같은 값을 받는다.</item>
/// <item><c>"hosts"</c> 키 뒤에서, 바로 앞 줄이 <c>"path"</c>·<c>"sdkPath"</c>인 <c>"sha256": "&lt;hex&gt;"</c> 줄(파일 항목)만 본다.
/// <c>build.source</c>·<c>dependencies</c>와 호스트 <c>archive</c>(앞 줄이 <c>"url"</c>)의 SHA-256은 건드리지 않는다.</item>
/// <item>바로 다음 줄이 <c>"blake3"</c>면 값을 바꾸고, 아니면 같은 들여쓰기로 새 줄을 넣는다. 다른 줄은 byte 단위로 그대로다
/// (JSON을 다시 쓰지 않는다 — <c>notes</c> 등의 표기를 지킨다).</item>
/// </list>
/// 사용 예(<c>record-blake3</c> 명령): <c>string updated = ThirdPartyBlake3Record.Apply(File.ReadAllText(path), hashes);</c>.
/// </summary>
public static class ThirdPartyBlake3Record
{
    private static readonly Regex Sha256Line = new("^(?<indent>[ \\t]*)\"sha256\": \"(?<hex>[0-9a-f]{64})\",?\\r?$", RegexOptions.CultureInvariant);

    private static readonly Regex FileKeyLine = new("^[ \t]*\"(path|sdkPath)\": \"", RegexOptions.CultureInvariant);

    private static readonly Regex Blake3Line = new("^[ \\t]*\"blake3\": \"[0-9a-f]{64}\",?\\r?$", RegexOptions.CultureInvariant);

    private static readonly Regex HexText = new("^[0-9a-f]{64}$", RegexOptions.CultureInvariant);

    /// <summary>
    /// <paramref name="manifestText"/>의 hosts 파일 항목에 <c>blake3</c>를 넣거나 바꾼 원문을 돌려준다.
    /// </summary>
    /// <param name="manifestText">manifest 원문.</param>
    /// <param name="blake3BySha256">파일 SHA-256(64자 소문자 hex) → BLAKE3(64자 소문자 hex).</param>
    /// <returns>바꾼 원문. 바꿀 것이 없으면 입력과 같다.</returns>
    /// <exception cref="FormatException"><c>"hosts"</c> 키가 없음, 대응의 hex 형식 오류, 대응의 SHA-256이 hosts 파일 항목에 없음,
    /// <c>"sha256"</c> 줄이 쉼표로 끝나지 않음(파일 항목은 뒤에 <c>size</c>가 온다).</exception>
    public static string Apply(string manifestText, IReadOnlyDictionary<string, string> blake3BySha256)
    {
        foreach ((string sha256, string blake3) in blake3BySha256)
        {
            if (!HexText.IsMatch(sha256) || !HexText.IsMatch(blake3))
            {
                throw new FormatException($"'{sha256}' -> '{blake3}': both must be 64 lowercase hex digits");
            }
        }

        string newline = manifestText.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : "\n";
        string[] lines = manifestText.Split('\n');
        int hosts = Array.FindIndex(lines, line => line.TrimStart().StartsWith("\"hosts\":", StringComparison.Ordinal));
        if (hosts < 0)
        {
            throw new FormatException("the manifest has no \"hosts\" key");
        }

        var used = new HashSet<string>(StringComparer.Ordinal);
        var output = new List<string>(lines.Length + blake3BySha256.Count);
        for (int index = 0; index < lines.Length; ++index)
        {
            string line = lines[index];
            output.Add(line);
            Match match = Sha256Line.Match(line);
            if (index <= hosts || !match.Success || !FileKeyLine.IsMatch(lines[index - 1]) ||
                !blake3BySha256.TryGetValue(match.Groups["hex"].Value, out string? blake3))
            {
                continue;
            }

            if (!line.TrimEnd('\r').EndsWith(','))
            {
                throw new FormatException($"line {index + 1}: a host file \"sha256\" line must end with ',' (size follows)");
            }

            used.Add(match.Groups["hex"].Value);
            string record = $"{match.Groups["indent"].Value}\"blake3\": \"{blake3}\",{(newline == "\r\n" ? "\r" : "")}";
            if (index + 1 < lines.Length && Blake3Line.IsMatch(lines[index + 1]))
            {
                ++index;
            }

            output.Add(record);
        }

        foreach (string sha256 in blake3BySha256.Keys)
        {
            if (!used.Contains(sha256))
            {
                throw new FormatException($"no host file has sha256 {sha256}");
            }
        }

        return string.Join('\n', output);
    }
}
