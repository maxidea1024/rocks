using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.Build.Cli;

/// <summary>
/// 묶음 문구(<see cref="PackageText"/>)의 번역을 번역 파일(<c>&lt;루트&gt;/Content/Localization/&lt;언어&gt;/*.json5</c>)에서 읽는다
/// (Docs/Design/Localization 6.6·7.2절). 실행 파일에 넣는 catalog처럼 확정했고(<c>accepted</c>가 번역 글자의 해시) 지금 원문을 번역한
/// (<c>translatedFrom</c>) 것만 쓰고 나머지는 원문이 보인다. catalog가 진단하고 버리는 잘못된 파일·항목은 여기서 묶기를 멈춘다.
/// </summary>
internal static partial class PackageTextTranslations
{
    public const string SourceCulture = "en";

    // 번역 파일이 아닌 도구 파일이다(7.1절).
    private static readonly string[] ReservedStems = ["Retired", "Waivers"];

    private static readonly string[] EntryFields = ["text", "translatedFrom", "state", "accepted"];

    private static readonly string[] HeaderFields = ["format", "culture", "domain", "texts"];

    // 원문 언어 파일만 갖는 쓰임 필드와 그 하나뿐인 값이다(7.6절 — 게임에 들어가지 않는 모듈의 문구). 묶음 문구는 이런 파일에 있어도 쓴다:
    // 프로그램 모듈(Programs)의 문구가 모두 도구 문구다.
    private const string UseField = "use";
    private const string ToolsUse = "tools";

    private static readonly string[] States = ["new", "translated", "reviewed", "needs-review"];

    // 정규화하면 다른 태그가 되는 두 글자 언어 코드(CLDR languageAlias)다. 세 글자 코드·지역의 별칭은 text-check가 알린다.
    private static readonly string[] OldLanguages = ["bh", "in", "iw", "ji", "jw", "mo", "sh", "tl", "tw"];

    // 원문에서 만들어 쓰는 pseudo 언어다(폴더로 두지 않는다).
    private const string PseudoCulture = "en-XA";

    // TextAcceptanceHash의 글자 수다(BLAKE3 앞 8 hex).
    private const int AcceptanceHashLetters = 8;

    /// <summary>
    /// 언어 폴더 이름 → 번역이다(원문 언어 제외, 이름 순). <paramref name="localizationDirectory"/>가 없으면 빈 표다. 문구가 원문 언어 파일에
    /// 없거나 원문이 다르면(<c>text-sync</c>를 돌리지 않았거나 모으지 못하는 꼴로 적음), 또는 읽을 수 없는 번역 파일이 있으면
    /// <see cref="InvalidDataException"/>이다(빠진 이름으로 조용히 묶지 않는다).
    /// </summary>
    public static SortedDictionary<string, string> Read(string localizationDirectory, PackageText text)
    {
        var translations = new SortedDictionary<string, string>(StringComparer.Ordinal);
        if (!Directory.Exists(localizationDirectory))
        {
            return translations;
        }

        string? collected = Find(Path.Combine(localizationDirectory, SourceCulture), text, entry => Field(entry, "source"));
        if (collected != text.Source)
        {
            throw new InvalidDataException($"text key '{text.Key}' with the source \"{text.Source}\" is not in {localizationDirectory} ({SourceCulture}). " +
                "Declare it with PackageText.Loc and literal arguments, then run: RocksCommandlet text-sync");
        }

        foreach (string folder in Directory.GetDirectories(localizationDirectory).Order(StringComparer.Ordinal))
        {
            string culture = Path.GetFileName(folder);
            if (culture == SourceCulture)
            {
                continue;
            }

            if (!CultureFolder().IsMatch(culture) || OldLanguages.Contains(culture.Split('-')[0]) || culture == PseudoCulture)
            {
                throw new InvalidDataException($"{folder}: '{culture}' is not a normalized language tag.");
            }

            if (Find(folder, text, entry => Usable(entry, text)) is { } translation)
            {
                translations.Add(culture, translation);
            }
        }

        return translations;
    }

    /// <summary>번역의 확정 해시다(C++ <c>TextAcceptanceHash</c>와 같다).</summary>
    internal static string AcceptanceHash(string text) => Blake3.Hasher.Hash(Encoding.UTF8.GetBytes(text)).ToString()[..AcceptanceHashLetters];

    // folder의 번역 파일 하나에 있는 문구 항목을 read로 읽는다(없으면 null). 두 파일에 있으면 어느 쪽인지 정할 수 없어 오류다(항목의 상태와 무관 —
    // catalog도 둘 다 버린다).
    private static string? Find(string folder, PackageText text, Func<JsonElement, string?> read)
    {
        string? value = null;
        string? owner = null;
        string[] files = Directory.Exists(folder) ? Directory.GetFiles(folder, "*.json5") : [];
        foreach (string file in files.Order(StringComparer.Ordinal))
        {
            string domain = Path.GetFileNameWithoutExtension(file);
            if (ReservedStems.Contains(domain, StringComparer.OrdinalIgnoreCase))
            {
                continue;
            }

            try
            {
                using JsonDocument document = Json5Reader.ParseDocument(File.ReadAllBytes(file));
                JsonElement root = document.RootElement;
                string culture = Path.GetFileName(folder);
                if (root.EnumerateObject().FirstOrDefault(field => !HeaderFields.Contains(field.Name) && !(culture == SourceCulture && field.Name == UseField))
                    is { Value.ValueKind: not JsonValueKind.Undefined } unknown)
                {
                    throw new InvalidDataException($"unknown file field '{unknown.Name}'");
                }

                if (root.TryGetProperty(UseField, out JsonElement use) && use.GetString() != ToolsUse)
                {
                    throw new InvalidDataException($"'{UseField}' must be '{ToolsUse}'");
                }

                if (root.GetProperty("format").GetInt32() != 1 || Field(root, "culture") != culture || Field(root, "domain") != domain)
                {
                    throw new InvalidDataException("the header does not match the folder and the file name (format 1, culture, domain, texts)");
                }

                if (!root.GetProperty("texts").TryGetProperty(text.Key, out JsonElement entry))
                {
                    continue;
                }

                if (owner is not null)
                {
                    throw new InvalidDataException($"text key '{text.Key}' is in two files (also {owner})");
                }

                owner = file;
                value = read(entry);
            }
            catch (Exception error) when (error is Json5Exception or KeyNotFoundException or InvalidOperationException or FormatException or InvalidDataException)
            {
                throw new InvalidDataException($"{file}: {error.Message}", error);
            }
        }

        return value;
    }

    // 묶음에 넣을 번역 글자다. 아직 쓸 수 없으면(새 문구, 확정 전, 옛 원문의 번역) null이다.
    private static string? Usable(JsonElement entry, PackageText text)
    {
        if (entry.EnumerateObject().FirstOrDefault(field => !EntryFields.Contains(field.Name)) is { Value.ValueKind: not JsonValueKind.Undefined } unknown)
        {
            throw new InvalidDataException($"text key '{text.Key}' has the unknown field '{unknown.Name}'");
        }

        string? translation = Field(entry, "text");
        string? translatedFrom = Field(entry, "translatedFrom");
        string? state = Field(entry, "state");
        if (state is not null && !States.Contains(state))
        {
            throw new InvalidDataException($"text key '{text.Key}' has the unknown state '{state}'");
        }

        if (translation is not null && (state == "new" || translatedFrom is null))
        {
            throw new InvalidDataException($"text key '{text.Key}' has a 'text' " + (state == "new" ? "but also 'state: new'" : "without 'translatedFrom'"));
        }

        if (string.IsNullOrEmpty(translation) || translatedFrom != text.Source || Field(entry, "accepted") != AcceptanceHash(translation))
        {
            return null;
        }

        string letters = Literal(translation) ?? throw new InvalidDataException($"text key '{text.Key}' is a package text and cannot have '{{' or '}}'");
        int count = letters.EnumerateRunes().Count();
        return text.MaxChars == 0 || count <= text.MaxChars
            ? letters
            : throw new InvalidDataException($"text key '{text.Key}' has {count} characters, over the limit of {text.MaxChars} (maxChars)");
    }

    private static string? Field(JsonElement entry, string name) => entry.TryGetProperty(name, out JsonElement value) ? value.GetString() : null;

    // 정규화한 언어 태그다: 언어, 문자 체계, 지역, 변이형(8.2절).
    [GeneratedRegex("^[a-z]{2,3}(-[A-Z][a-z]{3})?(-([A-Z]{2}|[0-9]{3}))?(-([a-z0-9]{5,8}|[0-9][a-z0-9]{3}))*$", RegexOptions.CultureInvariant)]
    private static partial Regex CultureFolder();

    /// <summary>번역·원문 패턴(5.2절)의 글자다: <c>''</c>는 따옴표 하나다. 서식 인자가 있으면 null이다.</summary>
    internal static string? Literal(string pattern) =>
        pattern.AsSpan().ContainsAny('{', '}') ? null : pattern.Replace("''", "'", StringComparison.Ordinal);
}
