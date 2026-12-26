using System.Security;
using System.Text;

namespace Rocks.Build.Cli;

/// <summary>
/// 묶음 문구를 플랫폼 파일로 쓴다(Docs/Design/Localization 6.6절): Android는 <c>res/values*/strings.xml</c>, iOS는
/// <c>&lt;언어&gt;.lproj/InfoPlist.strings</c>다. 번역이 하나라도 있으면 원문 언어 판도 함께 쓴다 — 없으면 OS가 영어를 고른 사용자에게 다음 선호
/// 언어의 번역을 보인다.
/// </summary>
internal static class PackageTextFiles
{
    /// <summary>앱 이름의 Android 문자열 자원 이름이다(UE <c>@string/app_name</c>과 같다).</summary>
    public const string AndroidDisplayName = "app_name";

    // 번역의 언어와 기기가 자원을 찾는 다른 언어 코드다. 노르웨이어 기기의 언어는 nb·nn이고, Android는 no 폴더를 찾지 않는다. iOS가 찾는지는
    // 정해진 문서가 없어 똑같이 쓴다.
    private static readonly (string Tag, string Other)[] LanguageAliases = [("no", "nb"), ("no", "nn")];

    // Android는 자원을 고를 때 he·id·yi를 옛 코드로도 바꿔 찾는다(ResourcesImpl adjustLanguageTag — 지금 버전도 같다).
    private static readonly (string Tag, string Other)[] AndroidLanguageAliases = [("he", "iw"), ("id", "in"), ("yi", "ji"), .. LanguageAliases];

    /// <summary>
    /// <paramref name="directory"/>(자원 폴더 <c>res</c>)에 앱 이름을 쓴다. 폴더는 비어 있어야 한다. 폴더 이름의 언어는 BCP 47 꼴
    /// (<c>values-b+zh+Hant</c>)이다.
    /// </summary>
    public static void WriteAndroid(string directory, string localizationDirectory, PackageText displayName)
    {
        void Write(string qualifier, string value)
        {
            string folder = Directory.CreateDirectory(Path.Combine(directory, "values" + qualifier)).FullName;
            File.WriteAllText(Path.Combine(folder, "strings.xml"),
                "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<resources>\n" +
                $"    <string name=\"{AndroidDisplayName}\" formatted=\"false\">{AndroidValue(value)}</string>\n</resources>\n", new UTF8Encoding(false));
        }

        string source = SourceValue(displayName);
        Write("", source);
        SortedDictionary<string, string> translations = PackageTextTranslations.Read(localizationDirectory, displayName);
        if (translations.Count == 0)
        {
            return;
        }

        Write("-b+" + PackageTextTranslations.SourceCulture, source);
        foreach ((string culture, string value) in WithAliases(translations, AndroidLanguageAliases))
        {
            Write("-b+" + culture.Replace('-', '+'), value);
        }
    }

    // 번역마다 aliases의 다른 언어 코드로도 넣은 표다. 그 언어의 번역이 따로 있으면 그것을 쓴다.
    private static SortedDictionary<string, string> WithAliases(SortedDictionary<string, string> translations, (string Tag, string Other)[] aliases)
    {
        var all = new SortedDictionary<string, string>(translations, StringComparer.Ordinal);
        foreach ((string culture, string value) in translations)
        {
            string language = culture.Split('-')[0];
            foreach ((_, string other) in aliases.Where(pair => pair.Tag == language))
            {
                all.TryAdd(other + culture[language.Length..], value);
            }
        }

        return all;
    }

    /// <summary>
    /// 번들 루트 <paramref name="bundle"/>에 언어마다 <c>InfoPlist.strings</c>를 쓴다. <paramref name="texts"/>는 Info.plist 키와 문구다. 번역이
    /// 없으면 아무것도 쓰지 않는다(Info.plist의 원문이 보인다).
    /// </summary>
    public static void WriteIos(string bundle, string localizationDirectory, IReadOnlyList<(string Name, PackageText Text)> texts)
    {
        var files = new SortedDictionary<string, StringBuilder>(StringComparer.Ordinal);
        void Add(string culture, string name, string value)
        {
            if (!files.TryGetValue(culture, out StringBuilder? file))
            {
                files.Add(culture, file = new StringBuilder());
            }

            file.Append(name).Append(" = \"").Append(IosValue(value)).Append("\";\n");
        }

        foreach ((string name, PackageText text) in texts)
        {
            foreach ((string culture, string value) in WithAliases(PackageTextTranslations.Read(localizationDirectory, text), LanguageAliases))
            {
                Add(culture, name, value);
            }
        }

        if (files.Count == 0)
        {
            return;
        }

        foreach ((string name, PackageText text) in texts)
        {
            Add(PackageTextTranslations.SourceCulture, name, SourceValue(text));
        }

        foreach ((string culture, StringBuilder file) in files)
        {
            string folder = Directory.CreateDirectory(Path.Combine(bundle, culture + ".lproj")).FullName;
            File.WriteAllText(Path.Combine(folder, "InfoPlist.strings"), file.ToString(), new UTF8Encoding(false));
        }
    }

    /// <summary>원문의 글자다(<c>''</c>는 따옴표 하나). 서식 인자는 입력 검증이 막는다.</summary>
    public static string SourceValue(PackageText text) => PackageTextTranslations.Literal(text.Source)
        ?? throw new ArgumentException($"Package text {text.Key} has a format argument: {text.Source}");

    // 문자열 자원의 글자다(`formatted="false"` — `%`는 서식이 아니라 글자다): XML 이스케이프에 더해 `\`·따옴표를 `\`로 적고, 빈칸을 지키려고 큰따옴표로 감싼다. 감싸면 처음의 `@`·`?`도 글자다.
    private static string AndroidValue(string value) => "\"" + SecurityElement.Escape(
        value.Replace("\\", "\\\\", StringComparison.Ordinal).Replace("\"", "\\\"", StringComparison.Ordinal).Replace("'", "\\'", StringComparison.Ordinal)
            .Replace("\n", "\\n", StringComparison.Ordinal)) + "\"";

    private static string IosValue(string value) => value.Replace("\\", "\\\\", StringComparison.Ordinal)
        .Replace("\"", "\\\"", StringComparison.Ordinal).Replace("\n", "\\n", StringComparison.Ordinal);
}
