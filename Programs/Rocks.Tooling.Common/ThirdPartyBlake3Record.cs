using System.Text.RegularExpressions;

namespace Rocks.Tooling.Common;

/// <summary>
/// binary manifest(<c>ThirdParty.json</c>) 원문의 <c>hosts</c> 파일 항목에 <c>blake3</c> 칸을 넣는다(Docs/Design/ContentHash.ko.md 4.1.3절).
/// <list type="bullet">
/// <item>입력은 파일 SHA-256 → BLAKE3 대응이다. BLAKE3는 내용의 함수이므로 같은 SHA-256 항목은 모두 같은 값을 받는다.</item>
/// <item><c>"hosts"</c> 키 뒤에서, 바로 앞 줄이 <c>"path"</c>·<c>"sdkPath"</c>·<c>"packagePath"</c>인 <c>"sha256": "&lt;hex&gt;"</c> 줄(파일 항목)만 본다.
/// <c>build.source</c>·<c>dependencies</c>와 호스트 <c>archive</c>(앞 줄이 <c>"url"</c>)의 SHA-256은 건드리지 않는다.</item>
/// <item>바로 다음 줄이 <c>"blake3"</c>면 값을 바꾸고, 아니면 같은 들여쓰기로 새 줄을 넣는다. 다른 줄은 byte 단위로 그대로다
/// (JSON을 다시 쓰지 않는다 — <c>notes</c> 등의 표기를 지킨다).</item>
/// </list>
/// 사용 예(<c>record-blake3</c> 명령): <c>string updated = ThirdPartyBlake3Record.Apply(File.ReadAllText(path), hashes);</c>.
/// </summary>
public static class ThirdPartyBlake3Record
{
    private static readonly Regex Sha256Line = new("^(?<indent>[ \\t]*)\"sha256\": \"(?<hex>[0-9a-f]{64})\",?\\r?$", RegexOptions.CultureInvariant);

    private static readonly Regex FileKeyLine = new("^[ \\t]*\"(path|sdkPath|packagePath)\": \"", RegexOptions.CultureInvariant);

    // 바꿀 기존 blake3 줄이다(공백 모양과 값 형식은 가리지 않는다 — 다시 읽기 검사가 결과를 확인한다).
    private static readonly Regex Blake3Line = new("^[ \\t]*\"blake3\"\\s*:", RegexOptions.CultureInvariant);

    private static readonly Regex HexText = new("^[0-9a-f]{64}$", RegexOptions.CultureInvariant);

    /// <summary>
    /// <c>record-blake3</c>의 본체다. <paramref name="root"/>의 Engine binary manifest마다 현재 호스트 저장소 파일을 확인하고(크기·SHA-256 —
    /// <see cref="ThirdPartyStore.VerifyAndHash"/>, 같은 읽기에서 BLAKE3를 구한다), 고친 원문을 다시 읽어 모든 파일의 blake3가 계산값과 같은지
    /// 본다. 어느 라이브러리에서든 문제가 하나라도 있으면 아무 파일도 쓰지 않는다. 모두 맞으면 바뀐 manifest만 임시 파일에 쓰고 이름을 바꾼다.
    /// </summary>
    /// <param name="root">저장소 루트.</param>
    /// <param name="storeRoot">제3자 저장소 루트.</param>
    /// <param name="hostKey">현재 호스트 키.</param>
    /// <param name="library">한 라이브러리(폴더 이름)만. 그 라이브러리가 대상이 아니면(없음·system·호스트 없음) 문제다.</param>
    /// <param name="report">라이브러리마다 한 줄(<c>&lt;이름&gt; (&lt;호스트&gt;): N files[ (unchanged)]</c>)을 받는다.</param>
    /// <returns>문제 목록. 비어 있으면 기록했다.</returns>
    public static IReadOnlyList<string> Record(string root, string storeRoot, string hostKey, string? library, Action<string> report)
    {
        string engineRoot = Path.Combine(Path.GetFullPath(root), ThirdPartyManifest.EngineThirdPartyRoot);
        var problems = new List<string>();
        var writes = new List<(string Path, string Text)>();
        var lines = new List<string>();
        int processed = 0;
        foreach (string directory in Directory.EnumerateDirectories(engineRoot).Order(StringComparer.Ordinal))
        {
            string manifestPath = Path.Combine(directory, ThirdPartyManifest.FileName);
            if ((library is not null && !string.Equals(Path.GetFileName(directory), library, StringComparison.Ordinal)) || !File.Exists(manifestPath))
            {
                continue;
            }

            ThirdPartyManifest manifest = ThirdPartyManifest.Read(directory);
            if (manifest.Kind != ThirdPartyKind.Binary || !manifest.Binary!.Hosts.TryGetValue(hostKey, out ThirdPartyHost? host) || host.StoreKey is null)
            {
                continue;
            }

            ++processed;
            IReadOnlyList<string> stored = ThirdPartyStore.VerifyAndHash(storeRoot, manifest, host, out IReadOnlyDictionary<string, string> byPath);
            if (stored.Count != 0)
            {
                problems.AddRange(stored);
                problems.Add($"{manifest.Name}: the store does not match the manifest sha256; run bootstrap first");
                continue;
            }

            var bySha256 = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (ThirdPartyHostFile file in host.Files)
            {
                if (file.Sha256 is not null)
                {
                    bySha256[file.Sha256] = byPath[file.Path];
                }
            }

            string text = File.ReadAllText(manifestPath);
            string updated;
            try
            {
                updated = Apply(text, bySha256);
                ThirdPartyHost check = ThirdPartyManifest.ParseText(updated, manifestPath).Binary!.Host(hostKey);
                foreach (ThirdPartyHostFile file in check.Files.Where(file => file.Sha256 is not null && file.Blake3 != byPath[file.Path]))
                {
                    problems.Add($"{manifest.Name}: {file.Path} blake3 would be {file.Blake3 ?? "missing"} after recording, expected {byPath[file.Path]}");
                }
            }
            catch (FormatException error)
            {
                problems.Add($"{manifest.Name}: {error.Message}");
                continue;
            }

            if (!string.Equals(text, updated, StringComparison.Ordinal))
            {
                writes.Add((manifestPath, updated));
            }

            lines.Add($"{manifest.Name} ({hostKey}): {bySha256.Count} files{(text == updated ? " (unchanged)" : "")}");
        }

        if (library is not null && processed == 0)
        {
            problems.Add($"{library}: not a binary library with stored files for host {hostKey}");
        }

        if (problems.Count != 0)
        {
            return problems;
        }

        foreach ((string path, string text) in writes)
        {
            string temporary = path + ".record-blake3.tmp";
            File.WriteAllText(temporary, text);
            FileReplace.Move(temporary, path);
        }

        lines.ForEach(report);
        return problems;
    }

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
