using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 언어 이름 표(<see cref="NamesOutputPath"/>)를 만든다(LZ5e5b1): 표시 로캘(modern 언어의 지역 없는 로캘)마다 언어·문자 체계·
/// 지역·변형 코드의 이름과 <c>localePattern</c>·<c>localeSeparator</c>의 가운데 조각. 이름이 없는 칸은 CLDR 상속(parentLocales, subtag 떼기,
/// root)으로 풀고, root에도 없으면 빈 칸(런타임이 코드를 쓴다 — UTS #35)이다. 표시 로캘은 비교형 키 순이다.
/// 설계: Docs/Design/Localization/08-Runtime.ko.md 8.4절 "LZ5e5b 구현 규칙".
/// </summary>
public static partial class CldrTables
{
    public const string NamesOutputPath = "Engine/Source/Runtime/TextCatalog/Private/CldrNames.generated.h";

    private const string NamesDirectory = "cldr-localenames-full/main/";
    private const string LanguagesFile = "languages.json";
    private const string ScriptsFile = "scripts.json";
    private const string TerritoriesFile = "territories.json";
    private const string VariantsFile = "variants.json";
    private const string PatternsFile = "localeDisplayNames.json";
    private const string RootLocaleId = "root";
    // 지역 코드 집합의 출처 로캘이다(UE ICU처럼 모든 지역에 이름을 준다 — 8.4절 "LZ5e5b 구현 규칙").
    private const string EnglishLocale = "en";
    private const string AltMarker = "-alt-";
    private const string FirstPlaceholder = "{0}";
    private const string SecondPlaceholder = "{1}";
    // 로캘 하나의 이름 글자는 uint16 offset으로 가리킨다.
    private const int MaxLocaleTextBytes = ushort.MaxValue;

    private static readonly string[] NameFiles = [LanguagesFile, ScriptsFile, TerritoriesFile, VariantsFile, PatternsFile];

    /// <summary>원본에서 생성한 언어 이름 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string GenerateNames(string root) => Guarded(() => BuildNames(root));

    private sealed class NameSource
    {
        public readonly Dictionary<string, JsonElement?> Kinds = new(StringComparer.Ordinal);
    }

    private sealed class NameCodes
    {
        public string[] Languages = [];
        public string[] Scripts = [];
        public string[] Regions = [];
        public string[] Variants = [];

        public int SlotCount => Languages.Length + Scripts.Length + Regions.Length + Variants.Length + 2;
    }

    private static string BuildNames(string root)
    {
        using var sources = new Sources(root);
        Data tags = LoadTagData(sources);
        JsonElement coverage = sources.Load(CoverageInput).GetProperty("coverageLevels");
        JsonElement available = sources.Load(AvailableInput).GetProperty("availableLocales").GetProperty("full");
        SortedSet<string> modern = ModernLocales(coverage, available);

        var display = new SortedSet<string>(modern.Where(locale => locale != RootLanguage && !HasRegion(locale)), StringComparer.Ordinal);
        SortedSet<string> vendored = NameLocales(tags, display);
        CheckVendoredNames(sources, vendored);

        var loaded = new Dictionary<string, NameSource>(StringComparer.Ordinal);
        foreach (string locale in vendored)
        {
            loaded[locale] = LoadNameSource(sources, locale);
        }

        NameCodes codes = CollectNameCodes(tags, available, loaded[EnglishLocale]);
        var table = new SortedDictionary<string, (string Id, string[] Value)>(StringComparer.Ordinal);
        var keyed = new SortedDictionary<string, (string Id, string Value)>(StringComparer.Ordinal);
        foreach (string locale in display)
        {
            string[] slots = ResolveSlots(tags, loaded, codes, locale);
            string key = MatchKey(tags, locale) ?? throw new FormatException($"{LibraryName}: name locale {locale} has no likely subtags");
            AddKeyed(keyed, key, (locale, string.Join('\u0001', slots)), "name locale");
            table.TryAdd(key, (locale, slots));
        }

        string[] rootSlots = ResolveSlots(tags, loaded, codes, RootLanguage);
        string digest = NamesDigest(sources.Hashes);
        return EmitNames(sources.CldrVersion, digest, codes, table, rootSlots);
    }

    private static bool IsScriptSubtag(string part) => part.Length == ScriptLetters && part.All(char.IsAsciiLetter);

    private static bool IsRegionSubtag(string part) =>
        (part.Length == 2 && part.All(char.IsAsciiLetter)) || (part.Length == 3 && part.All(char.IsAsciiDigit));

    private static bool HasRegion(string locale) => locale.Split('-').Skip(1).Any(IsRegionSubtag);

    // language[-Script][-Region] 뒤에 subtag가 더 있으면 변형이 있는 로캘이다.
    private static bool HasVariant(string locale)
    {
        string[] parts = locale.Split('-');
        int index = 1;
        if (index < parts.Length && IsScriptSubtag(parts[index]))
        {
            ++index;
        }

        if (index < parts.Length && IsRegionSubtag(parts[index]))
        {
            ++index;
        }

        return index != parts.Length;
    }

    // CLDR main 데이터 상속의 다음 로캘이다(parentLocales, 그다음 마지막 subtag 떼기, 결국 und).
    private static string NameParent(Data tags, string locale)
    {
        if (TryParentLocale(tags, locale, out string parent))
        {
            return parent;
        }

        int dash = locale.LastIndexOf('-');
        return dash < 0 ? RootLanguage : locale[..dash];
    }

    private static bool TryParentLocale(Data tags, string locale, out string parent)
    {
        parent = "";
        // 변형이 있는 로캘(be-tarask)은 parentLocales 키가 아니다(그 표는 language[-Script][-Region]만 쓴다).
        if (HasVariant(locale))
        {
            return false;
        }

        if (!tags.Parents.TryGetValue(Canonical(ParseTag(locale, ParentInput)), out Tag? found))
        {
            return false;
        }

        parent = Canonical(found);
        return true;
    }

    // 표시 로캘과 그 상속 사슬의 로캘(지역 있는 en-IN 등 포함), 그리고 und다.
    private static SortedSet<string> NameLocales(Data tags, IEnumerable<string> display)
    {
        var locales = new SortedSet<string>(StringComparer.Ordinal) { RootLanguage };
        foreach (string locale in display)
        {
            string step = locale;
            locales.Add(step);
            while (step != RootLanguage)
            {
                step = NameParent(tags, step);
                locales.Add(step);
            }
        }

        return locales;
    }

    // manifest의 이름 파일 로캘 목록이 고른 로캘과 정확히 같아야 한다(빠지거나 남는 로캘이 없다). 파일은 로캘 폴더 바로 아래의
    // 이름 파일(NameFiles)만이다.
    private static void CheckVendoredNames(Sources sources, SortedSet<string> locales)
    {
        var listed = new HashSet<string>(StringComparer.Ordinal);
        foreach (string name in sources.Manifest.Files.Keys.Where(name => name.StartsWith(NamesDirectory, StringComparison.Ordinal)))
        {
            string[] parts = name[NamesDirectory.Length..].Split('/');
            if (parts.Length != 2 || parts[0].Length == 0 || !NameFiles.Contains(parts[1], StringComparer.Ordinal))
            {
                throw new FormatException($"{LibraryName}: unexpected locale name file {name}");
            }

            listed.Add(parts[0]);
        }

        string[] missing = locales.Except(listed).Order(StringComparer.Ordinal).ToArray();
        string[] extra = listed.Except(locales).Order(StringComparer.Ordinal).ToArray();
        if (missing.Length != 0 || extra.Length != 0)
        {
            throw new FormatException(
                $"{LibraryName}: vendored locale name files differ from the name locales (missing: {string.Join(", ", missing)}; extra: {string.Join(", ", extra)})");
        }
    }

    private static NameSource LoadNameSource(Sources sources, string locale)
    {
        var source = new NameSource();
        foreach (string file in NameFiles)
        {
            string name = NamesDirectory + locale + "/" + file;
            if (!sources.Manifest.Files.ContainsKey(name))
            {
                source.Kinds[file] = null;
                continue;
            }

            JsonElement main = sources.Load(name).GetProperty("main");
            JsonElement entry = main.EnumerateObject().Single().Value;
            source.Kinds[file] = entry.GetProperty("localeDisplayNames");
        }

        return source;
    }

    // 이름 칸의 코드 집합이다: availableLocales full에 나온 언어(und 포함)·변형(소문자), 그 문자 체계와 그 언어들의 likely
    // 문자 체계, 그리고 en territories의 모든 지역(-alt- 제외). 지역은 모든 코드라 UE(ICU)처럼 어느 지역 태그에도 이름이 있다.
    private static NameCodes CollectNameCodes(Data tags, JsonElement available, NameSource english)
    {
        var languages = new SortedSet<string>(StringComparer.Ordinal) { RootLanguage };
        var scripts = new SortedSet<string>(StringComparer.Ordinal);
        var variants = new SortedSet<string>(StringComparer.Ordinal);
        foreach (JsonElement entry in available.EnumerateArray())
        {
            string[] parts = Text(entry).Split('-');
            CheckLanguage(parts[0], AvailableInput);
            languages.Add(parts[0]);
            foreach (string part in parts.Skip(1))
            {
                if (IsScriptSubtag(part))
                {
                    scripts.Add(part);
                }
                else if (!IsRegionSubtag(part))
                {
                    variants.Add(part.ToLowerInvariant());
                }
            }
        }

        foreach (string language in languages)
        {
            if (tags.Likely.TryGetValue(language, out Tag? likely))
            {
                scripts.Add(likely.Script);
            }
        }

        if (english.Kinds[TerritoriesFile] is not JsonElement territories)
        {
            throw new FormatException($"{LibraryName}: {EnglishLocale} has no {TerritoriesFile}");
        }

        var regions = new SortedSet<string>(StringComparer.Ordinal);
        foreach (JsonProperty region in territories.GetProperty("territories").EnumerateObject())
        {
            if (!region.Name.Contains(AltMarker, StringComparison.Ordinal))
            {
                CheckRegion(region.Name, TerritoriesFile);
                regions.Add(region.Name);
            }
        }

        return new NameCodes
        {
            Languages = languages.ToArray(),
            Scripts = scripts.ToArray(),
            Regions = regions.ToArray(),
            Variants = variants.ToArray(),
        };
    }

    // 표시 로캘 하나의 칸 값이다(언어·문자 체계·지역·변형 순, 그다음 localePattern·localeSeparator의 {0}과 {1} 사이). 빈 문자열은 이름 없음이다.
    private static string[] ResolveSlots(Data tags, Dictionary<string, NameSource> loaded, NameCodes codes, string locale)
    {
        var chain = new List<NameSource>();
        string step = locale;
        while (true)
        {
            chain.Add(loaded[step]);
            if (step == RootLanguage)
            {
                break;
            }

            step = NameParent(tags, step);
        }

        string Find(string file, string member, string code)
        {
            foreach (NameSource source in chain)
            {
                if (source.Kinds[file] is JsonElement names && names.TryGetProperty(member, out JsonElement group) &&
                    group.TryGetProperty(code, out JsonElement value))
                {
                    string text = Text(value);
                    if (text.Length == 0)
                    {
                        throw new FormatException($"{LibraryName}: {locale} has an empty {member} name for {code}");
                    }

                    return text;
                }
            }

            return "";
        }

        var slots = new List<string>(codes.SlotCount);
        slots.AddRange(codes.Languages.Select(code => Find(LanguagesFile, "languages", code)));
        slots.AddRange(codes.Scripts.Select(code => Find(ScriptsFile, "scripts", code)));
        slots.AddRange(codes.Regions.Select(code => Find(TerritoriesFile, "territories", code)));
        slots.AddRange(codes.Variants.Select(code => Find(VariantsFile, "variants", code.ToUpperInvariant())));
        string pattern = Find(PatternsFile, "localeDisplayPattern", "localePattern");
        string separator = Find(PatternsFile, "localeDisplayPattern", "localeSeparator");
        // 런타임은 {0} 앞·사이·{1} 뒤 조각으로 잇는다. 패턴은 {0} 하나가 {1} 하나보다 앞이고, 구분자는 "{0}…{1}" 꼴로 가운데만
        // 쓴다(ICU uloc_getDisplayName과 같다).
        if (!HasOrderedPlaceholders(pattern))
        {
            throw new FormatException($"{LibraryName}: {locale} has a locale pattern that is not one {{0}} before one {{1}}: {pattern}");
        }

        if (!HasOrderedPlaceholders(separator) || !separator.StartsWith(FirstPlaceholder, StringComparison.Ordinal) ||
            !separator.EndsWith(SecondPlaceholder, StringComparison.Ordinal))
        {
            throw new FormatException($"{LibraryName}: {locale} has a locale separator that is not {{0}}…{{1}}: {separator}");
        }

        string middle = separator[FirstPlaceholder.Length..^SecondPlaceholder.Length];
        if (middle.Length == 0)
        {
            throw new FormatException($"{LibraryName}: {locale} has an empty locale separator");
        }

        slots.Add(pattern);
        slots.Add(middle);
        return slots.ToArray();
    }

    private static int Occurrences(string text, string part)
    {
        int count = 0;
        for (int index = text.IndexOf(part, StringComparison.Ordinal); index >= 0;
             index = text.IndexOf(part, index + part.Length, StringComparison.Ordinal))
        {
            ++count;
        }

        return count;
    }

    private static bool HasOrderedPlaceholders(string pattern) =>
        Occurrences(pattern, FirstPlaceholder) == 1 && Occurrences(pattern, SecondPlaceholder) == 1 &&
        pattern.IndexOf(FirstPlaceholder, StringComparison.Ordinal) < pattern.IndexOf(SecondPlaceholder, StringComparison.Ordinal);

    // 이름 원본 파일은 수백 개라 이름 순 "경로 해시" 줄의 SHA-256 하나로 적는다.
    private static string NamesDigest(IReadOnlyDictionary<string, string> hashes)
    {
        var lines = new StringBuilder();
        foreach ((string name, string hash) in hashes.Where(pair => pair.Key.StartsWith(NamesDirectory, StringComparison.Ordinal)))
        {
            lines.Append(name).Append(' ').Append(hash).Append('\n');
        }

        return Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(lines.ToString())));
    }

    private static string EmitNames(string version, string digest, NameCodes codes,
        SortedDictionary<string, (string Id, string[] Value)> table, string[] rootSlots)
    {
        static string Count(int value) => value.ToString(CultureInfo.InvariantCulture);

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {version}, generator version {GeneratorVersion}. SHA-256 of the sorted");
        Line($"// \"{NamesDirectory}<locale>/<file> <sha-256>\" lines:");
        Line($"//   {digest}");
        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line();
        Line("namespace rocks::textcatalog::detail::cldrnames {");
        Line();
        Line($"inline constexpr char CldrVersion[] = \"{version}\";");
        Line();
        Line("// A slot is a name in a locale's text: offset and byte size (size 0 = no name, use the code).");
        Line("struct NameSlot {");
        Line("    uint16 offset;");
        Line("    uint16 size;");
        Line("};");
        Line();
        Line("// A display locale: match key (sorted), its name text, and its first slot in Slots.");
        Line("struct NameLocale {");
        Line("    const char* key;");
        Line("    const char* text;");
        Line("    uint32 firstSlot;");
        Line("};");
        Line();
        Line("// Slots per locale: languages, scripts, regions, variants (in code order), localePattern,");
        Line("// the localeSeparator text between {0} and {1}.");
        Line($"inline constexpr usize LanguageSlot = 0;");
        Line($"inline constexpr usize ScriptSlot = {Count(codes.Languages.Length)};");
        Line($"inline constexpr usize RegionSlot = {Count(codes.Languages.Length + codes.Scripts.Length)};");
        Line($"inline constexpr usize VariantSlot = {Count(codes.Languages.Length + codes.Scripts.Length + codes.Regions.Length)};");
        Line($"inline constexpr usize PatternSlot = {Count(codes.SlotCount - 2)};");
        Line($"inline constexpr usize SeparatorSlot = {Count(codes.SlotCount - 1)};");
        Line($"inline constexpr usize SlotsPerLocale = {Count(codes.SlotCount)};");
        Line();
        Line("// clang-format off");
        Line("// Language codes (sorted), then script, region, and variant (lowercase) codes.");
        EmitArray(text, "const char*", "LanguageCodes", codes.Languages.Select(CString), 10);
        EmitArray(text, "const char*", "ScriptCodes", codes.Scripts.Select(CString), 10);
        EmitArray(text, "const char*", "RegionCodes", codes.Regions.Select(CString), 10);
        EmitArray(text, "const char*", "VariantCodes", codes.Variants.Select(CString), 10);

        var slotLines = new List<string>();
        var locales = new List<string>();
        int index = 0;
        void EmitLocale(string name, string key, string[] slots)
        {
            var bytes = new List<byte>();
            var offsets = new Dictionary<string, int>(StringComparer.Ordinal);
            var pieces = new List<string>();
            var entries = new List<string>();
            foreach (string slot in slots)
            {
                if (slot.Length == 0)
                {
                    entries.Add("{0, 0}");
                    continue;
                }

                byte[] encoded = Encoding.UTF8.GetBytes(slot);
                if (!offsets.TryGetValue(slot, out int offset))
                {
                    offset = bytes.Count;
                    offsets[slot] = offset;
                    bytes.AddRange(encoded);
                    pieces.Add(slot);
                }

                if (bytes.Count > MaxLocaleTextBytes)
                {
                    throw new FormatException($"{LibraryName}: the names of {key} exceed {MaxLocaleTextBytes} bytes");
                }

                entries.Add($"{{{Count(offset)}, {Count(encoded.Length)}}}");
            }

            text.Append($"inline constexpr char {name}[] =\n");
            if (pieces.Count == 0)
            {
                text.Append("    \"\";\n");
            }

            for (int piece = 0; piece < pieces.Count; ++piece)
            {
                text.Append("    ").Append(CString(pieces[piece])).Append(piece + 1 == pieces.Count ? ";\n" : "\n");
            }

            slotLines.Add($"    // {key}");
            for (int entry = 0; entry < entries.Count; entry += 8)
            {
                slotLines.Add("    " + string.Join(", ", entries.Skip(entry).Take(8)) + ",");
            }

            locales.Add($"    {{{CString(key)}, {name}, {Count(index * codes.SlotCount)}}},");
            ++index;
        }

        Line("// Name text of each display locale.");
        foreach ((string key, (string _, string[] slots)) in table)
        {
            EmitLocale("Text_" + key.Replace('-', '_'), key, slots);
        }

        EmitLocale("Text_root", RootLocaleId, rootSlots);
        Line();
        Line("inline constexpr NameSlot Slots[] = {");
        foreach (string line in slotLines)
        {
            Line(line);
        }

        Line("};");
        Line();
        Line("// Display locales by match key (sorted). RootLocale is the last entry and not in the search range.");
        Line("inline constexpr NameLocale Locales[] = {");
        foreach (string line in locales)
        {
            Line(line);
        }

        Line("};");
        Line($"inline constexpr usize LocaleCount = {Count(table.Count)};");
        Line($"inline constexpr usize RootLocale = {Count(table.Count)};");
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::textcatalog::detail::cldrnames");
        return text.ToString();
    }
}
