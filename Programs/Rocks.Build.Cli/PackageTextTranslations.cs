using System.Text;
using System.Text.Json;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 묶음 문구(<see cref="PackageText"/>)의 번역을 번역 파일(<c>&lt;루트&gt;/Content/Localization/&lt;언어&gt;/*.json5</c>)에서 읽는다
/// (Docs/Design/Localization 6.6·7.2절). 실행 파일에 넣는 catalog와 같은 규칙이다: 확정했고(<c>accepted</c>가 번역 글자의 해시) 지금 원문을 번역한
/// (<c>translatedFrom</c>) 것만 쓴다. 나머지는 원문이 보인다.
/// </summary>
internal static class PackageTextTranslations
{
    public const string SourceCulture = "en";

    // 번역 파일이 아닌 도구 파일이다(7.1절).
    private static readonly string[] ReservedStems = ["Retired", "Waivers"];

    // TextAcceptanceHash의 글자 수다(BLAKE3 앞 8 hex).
    private const int AcceptanceHashLetters = 8;

    /// <summary>
    /// 언어 폴더 이름 → 번역이다(원문 언어 제외, 이름 순). <paramref name="localizationDirectory"/>가 없으면 빈 표다. 읽을 수 없는 번역 파일은
    /// <see cref="InvalidDataException"/>이다(빠진 이름으로 조용히 묶지 않는다).
    /// </summary>
    public static SortedDictionary<string, string> Read(string localizationDirectory, PackageText text)
    {
        var translations = new SortedDictionary<string, string>(StringComparer.Ordinal);
        if (!Directory.Exists(localizationDirectory))
        {
            return translations;
        }

        foreach (string folder in Directory.GetDirectories(localizationDirectory).Order(StringComparer.Ordinal))
        {
            string culture = Path.GetFileName(folder);
            if (culture == SourceCulture)
            {
                continue;
            }

            foreach (string file in Directory.GetFiles(folder, "*.json5").Order(StringComparer.Ordinal))
            {
                if (!ReservedStems.Contains(Path.GetFileNameWithoutExtension(file), StringComparer.OrdinalIgnoreCase) && Find(file, text) is { } translation &&
                    !translations.TryAdd(culture, translation))
                {
                    throw new InvalidDataException($"{file}: text key '{text.Key}' is translated in two files of culture {culture}.");
                }
            }
        }

        return translations;
    }

    /// <summary>번역의 확정 해시다(C++ <c>TextAcceptanceHash</c>와 같다).</summary>
    internal static string AcceptanceHash(string text) => Blake3.Hasher.Hash(Encoding.UTF8.GetBytes(text)).ToString()[..AcceptanceHashLetters];

    private static string? Find(string file, PackageText text)
    {
        try
        {
            using JsonDocument document = Json5Reader.ParseDocument(File.ReadAllBytes(file));
            if (!document.RootElement.GetProperty("texts").TryGetProperty(text.Key, out JsonElement entry) ||
                !entry.TryGetProperty("text", out JsonElement value) || value.GetString() is not { Length: > 0 } translation ||
                Field(entry, "translatedFrom") != text.Source || Field(entry, "accepted") != AcceptanceHash(translation))
            {
                return null;
            }

            return Literal(translation) ?? throw new InvalidDataException($"text key '{text.Key}' is a package text and cannot have '{{' or '}}'");
        }
        catch (Exception error) when (error is Json5Exception or KeyNotFoundException or InvalidOperationException or InvalidDataException)
        {
            throw new InvalidDataException($"{file}: {error.Message}", error);
        }
    }

    private static string? Field(JsonElement entry, string name) => entry.TryGetProperty(name, out JsonElement value) ? value.GetString() : null;

    /// <summary>번역·원문 패턴(5.2절)의 글자다: <c>''</c>는 따옴표 하나다. 서식 인자가 있으면 null이다.</summary>
    internal static string? Literal(string pattern) =>
        pattern.AsSpan().ContainsAny('{', '}') ? null : pattern.Replace("''", "'", StringComparison.Ordinal);
}
