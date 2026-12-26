using System.Globalization;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 통화 표(<see cref="CurrenciesOutputPath"/>)를 만든다(LZ9b): 숫자 profile과 같은 locale마다 통화 표기(패턴의 앞뒤 글자·묶음·소수점)와
/// 통화 기호(코드와 같은 것은 뺀다), 그 통화만의 표기(en-150의 유로는 다른 통화와 달리 기호가 앞이다), 그리고 통화마다의 소수 자리 수. 패턴이 계약 밖이면 만들지 않는다(<see cref="FormatException"/>).
/// 설계: Docs/Design/Localization/05-Formatting.ko.md 5.8절 "LZ9 구현 규칙".
/// </summary>
public static partial class CldrTables
{
    public const string CurrenciesOutputPath = "Core/Source/Runtime/Localization/Private/CldrCurrencies.generated.h";

    private const string CurrenciesFileName = "/currencies.json";
    private const string CurrencyDataInput = "cldr-core/supplemental/currencyData.json";
    private const string DefaultFractions = "DEFAULT";
    private const string CurrencyPatternFraction = ".00";
    private const char CurrencyMark = '\u00A4';
    private const char MinusMark = '-';
    private const int CurrencyCodeLetters = 3;
    private const int MaxCurrencyDigits = 4;

    // 앞뒤 글자에 올 수 있는 보이지 않는 글자다(비분리 공백, 방향 표지).
    private static readonly char[] CurrencyAffixCharacters = [CurrencyMark, MinusMark, NoBreakSpace, '\u200E', '\u200F', '\u061C'];

    /// <summary>원본에서 생성한 통화 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string GenerateCurrencies(string root) => Guarded(() => BuildCurrencies(root));

    /// <summary>
    /// currencyFormats standard 패턴을 양수·음수의 앞뒤 글자와 묶음 크기로 나눈다. 글자 안의 <c>¤</c>는 기호 자리, <c>-</c>는 부호 자리다.
    /// <c>¤#,##0.00</c>는 ("¤", "", "-¤", "", 3, 3)이다. 기호가 하나가 아니거나, 모르는 글자가 있거나, 소수부가 <c>.00</c>가 아니거나, 음수 패턴의
    /// 부호가 하나가 아니거나 숫자 부분이 다르면 <see cref="FormatException"/>이다.
    /// </summary>
    public static (string Prefix, string Suffix, string NegativePrefix, string NegativeSuffix, int Primary, int Secondary) ParseCurrencyPattern(
        string pattern)
    {
        string[] parts = pattern.Split(';');
        if (parts.Length > 2)
        {
            throw new FormatException($"{LibraryName}: currency pattern {pattern} has more than two parts");
        }

        (string prefix, string number, string suffix) = SplitCurrencyPattern(pattern, parts[0], minusSigns: 0);
        if (!number.EndsWith(CurrencyPatternFraction, StringComparison.Ordinal))
        {
            throw new FormatException($"{LibraryName}: currency pattern {pattern} does not end with {CurrencyPatternFraction}");
        }

        (int primary, int secondary) = ParseGrouping(pattern, number[..^CurrencyPatternFraction.Length]);
        if (parts.Length == 1)
        {
            return (prefix, suffix, MinusMark + prefix, suffix, primary, secondary);
        }

        (string negativePrefix, string negativeNumber, string negativeSuffix) = SplitCurrencyPattern(pattern, parts[1], minusSigns: 1);
        return negativeNumber == number
            ? (prefix, suffix, negativePrefix, negativeSuffix, primary, secondary)
            : throw new FormatException($"{LibraryName}: currency pattern {pattern} writes negative numbers differently");
    }

    private static (string Prefix, string Number, string Suffix) SplitCurrencyPattern(string pattern, string part, int minusSigns)
    {
        int first = part.IndexOfAny(['#', '0']);
        int last = part.LastIndexOfAny(['#', '0']);
        string affixes = first < 0 ? "" : part[..first] + part[(last + 1)..];
        if (affixes.Count(character => character == CurrencyMark) != 1 || affixes.Count(character => character == MinusMark) != minusSigns ||
            affixes.Any(character => !CurrencyAffixCharacters.Contains(character)))
        {
            throw new FormatException($"{LibraryName}: currency pattern {pattern} needs one currency sign and {minusSigns} minus signs around the number");
        }

        return (part[..first], part[first..(last + 1)], part[(last + 1)..]);
    }

    /// <summary>
    /// 기호의 숫자 쪽 끝 글자가 글자라서 숫자와의 사이에 공백이 필요한지다(CLDR currencySpacing의 <c>[[:^S:]&amp;[:^Z:]]</c>).
    /// trailing이면 기호가 숫자 앞에 와서 끝 글자를, 아니면 첫 글자를 본다. <c>$</c>는 아니고 <c>CHF</c>·<c>kr.</c>는 맞다.
    /// </summary>
    public static bool CurrencySymbolNeedsSpace(string symbol, bool trailing)
    {
        Rune[] runes = symbol.EnumerateRunes().ToArray();
        UnicodeCategory category = Rune.GetUnicodeCategory(trailing ? runes[^1] : runes[0]);
        return category is not (UnicodeCategory.CurrencySymbol or UnicodeCategory.MathSymbol or UnicodeCategory.ModifierSymbol or
            UnicodeCategory.OtherSymbol or UnicodeCategory.SpaceSeparator or UnicodeCategory.LineSeparator or UnicodeCategory.ParagraphSeparator);
    }

    // 통화 표기 하나다. 앞뒤 글자의 ¤는 기호, -는 부호 자리다.
    private sealed record CurrencyFormat(string Prefix, string Suffix, string NegativePrefix, string NegativeSuffix, int Primary, int Secondary,
        string Decimal, string Group);

    // 기호가 코드와 다르거나 자기 표기가 있는 통화 하나다.
    private sealed record CurrencyEntry(string Code, string Symbol, CurrencyFormat Format);

    private sealed record CurrencyProfile(CurrencyFormat Format, CurrencyEntry[] Entries)
    {
        // 배열은 record의 기본 비교가 값 비교가 아니라 직접 비교한다(내용이 같은 profile은 하나로 둔다).
        public bool Equals(CurrencyProfile? other) => other is not null && Format == other.Format && Entries.SequenceEqual(other.Entries);

        public override int GetHashCode() => HashCode.Combine(Format, Entries.Length);
    }

    private static string BuildCurrencies(string root)
    {
        using var sources = new Sources(root);
        Data tags = LoadTagData(sources);
        JsonElement coverage = sources.Load(CoverageInput).GetProperty("coverageLevels");
        JsonElement available = sources.Load(AvailableInput).GetProperty("availableLocales").GetProperty("full");
        SortedDictionary<string, int> digits = CurrencyDigits(
            Supplemental(sources.Load(CurrencyDataInput), CurrencyDataInput, sources.CldrVersion).GetProperty("currencyData").GetProperty("fractions"));

        // 숫자 표와 같은 locale이다(런타임이 같은 사슬로 찾는다).
        SortedSet<string> locales = ModernLocales(coverage, available);
        CheckVendoredMain(sources, locales, NumbersDirectory, NumbersFileName, CurrenciesFileName);
        CurrencyProfile? rootProfile = null;
        var table = new SortedDictionary<string, (string Id, CurrencyProfile Profile)>(StringComparer.Ordinal);
        foreach (string locale in locales)
        {
            JsonElement Numbers(string fileName) =>
                sources.Load(NumbersDirectory + locale + fileName).GetProperty("main").GetProperty(locale).GetProperty("numbers");
            CurrencyProfile profile = BuildCurrencyProfile(locale, Numbers(NumbersFileName), Numbers(CurrenciesFileName).GetProperty("currencies"));
            if (locale == RootLanguage)
            {
                rootProfile = profile;
                continue;
            }

            string key = MatchKey(tags, locale) ?? throw new FormatException($"{LibraryName}: currency locale {locale} has no likely subtags");
            AddKeyed(table, key, (locale, profile), "currency locale");
        }

        return EmitCurrencies(sources, table, rootProfile ?? throw new FormatException($"{LibraryName}: the root (und) currencies are missing"), digits);
    }

    // 소수 자리 수가 기본(DEFAULT)과 다른 통화만 담는다. 기본은 빈 키다.
    private static SortedDictionary<string, int> CurrencyDigits(JsonElement fractions)
    {
        int Digits(string code, JsonElement entry)
        {
            if (Text(entry.GetProperty("_rounding")) != "0" || !int.TryParse(Text(entry.GetProperty("_digits")), NumberStyles.None,
                    CultureInfo.InvariantCulture, out int count) || count > MaxCurrencyDigits)
            {
                throw new FormatException($"{LibraryName}: currency {code} has a rounding step or a digit count that is not supported");
            }

            return count;
        }

        int standard = Digits(DefaultFractions, fractions.GetProperty(DefaultFractions));
        var table = new SortedDictionary<string, int>(StringComparer.Ordinal) { [""] = standard };
        foreach (JsonProperty entry in fractions.EnumerateObject().Where(entry => entry.Name != DefaultFractions))
        {
            CheckCurrencyCode(entry.Name, CurrencyDataInput);
            int count = Digits(entry.Name, entry.Value);
            if (count != standard)
            {
                table.Add(entry.Name, count);
            }
        }

        return table;
    }

    private static void CheckCurrencyCode(string code, string source)
    {
        if (code.Length != CurrencyCodeLetters || !code.All(char.IsAsciiLetterUpper))
        {
            throw new FormatException($"{LibraryName}: {source} has the currency code {code}, which is not three capital letters");
        }
    }

    private static CurrencyProfile BuildCurrencyProfile(string locale, JsonElement numbers, JsonElement currencies)
    {
        string system = Text(numbers.GetProperty("defaultNumberingSystem"));
        JsonElement symbols = numbers.GetProperty("symbols-numberSystem-" + system);
        string pattern = Text(numbers.GetProperty("currencyFormats-numberSystem-" + system).GetProperty("standard"));
        string Symbol(string special, string name)
        {
            string value = Text(symbols.TryGetProperty(special, out JsonElement found) ? found : symbols.GetProperty(name));
            return value.Length != 0 ? value : throw new FormatException($"{LibraryName}: {locale} symbol {name} is empty");
        }

        // 통화가 따로 적지 않은 것은 그 언어의 표기다.
        CurrencyFormat Format(string shownPattern, string point, string group)
        {
            (string prefix, string suffix, string negativePrefix, string negativeSuffix, int primary, int secondary) = ParseCurrencyPattern(shownPattern);
            return new CurrencyFormat(prefix, suffix, negativePrefix, negativeSuffix, primary, secondary, point, group);
        }

        CurrencyFormat standard = Format(pattern, Symbol("currencyDecimal", "decimal"), Symbol("currencyGroup", "group"));
        var entries = new List<CurrencyEntry>();
        foreach (JsonProperty currency in currencies.EnumerateObject().OrderBy(entry => entry.Name, StringComparer.Ordinal))
        {
            CheckCurrencyCode(currency.Name, locale + CurrenciesFileName);
            string Own(string name, string inherited)
            {
                string value = currency.Value.TryGetProperty(name, out JsonElement own) ? Text(own) : inherited;
                return value.Length != 0 ? value : throw new FormatException($"{LibraryName}: {locale} {name} of {currency.Name} is empty");
            }

            string shown = Own("symbol", currency.Name);
            CurrencyFormat format = Format(Own("pattern", pattern), Own("decimal", standard.Decimal), Own("group", standard.Group));
            if (shown != currency.Name || format != standard)
            {
                entries.Add(new CurrencyEntry(currency.Name, shown, format));
            }
        }

        return new CurrencyProfile(standard, entries.ToArray());
    }

    private static string EmitCurrencies(Sources sources, SortedDictionary<string, (string Id, CurrencyProfile Profile)> table,
        CurrencyProfile rootProfile, SortedDictionary<string, int> digits)
    {
        var profiles = new List<CurrencyProfile> { rootProfile };
        var indices = new Dictionary<CurrencyProfile, int> { [rootProfile] = 0 };
        foreach ((string _, CurrencyProfile profile) in table.Values)
        {
            if (indices.TryAdd(profile, profiles.Count))
            {
                profiles.Add(profile);
            }
        }

        // 기호 글자와 표기는 따로 모아 색인으로 가리킨다.
        string[] symbols = profiles.SelectMany(profile => profile.Entries).Select(entry => entry.Symbol).Distinct(StringComparer.Ordinal)
            .Order(StringComparer.Ordinal).ToArray();
        CurrencyFormat[] formats = profiles.SelectMany(profile => profile.Entries.Select(entry => entry.Format).Prepend(profile.Format)).Distinct().ToArray();

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        string Flag(bool value) => value ? "true" : "false";
        string Index<TValue>(TValue[] values, TValue value) => Array.IndexOf(values, value).ToString(CultureInfo.InvariantCulture);
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {sources.CldrVersion}, generator version {GeneratorVersion}. Source SHA-256:");
        EmitSourceHashes(text, sources, NumbersDirectory, "/{currencies,numbers}.json");
        Line($"// Currency profiles {profiles.Count} for {table.Count} keys, {profiles.Sum(profile => profile.Entries.Length)} currency entries, {formats.Length} formats.");
        Line("#pragma once");
        Line();
        Line("#include \"CldrRules.generated.h\"");
        Line();
        Line("namespace rocks::detail::cldr {");
        Line();
        Line("// clang-format off");
        Line("// Fraction digits of a currency that does not use DefaultCurrencyDigits. Sorted by code.");
        Line("struct CurrencyDigits {");
        Line("    char code[4];");
        Line("    uint8 digits;");
        Line("};");
        Line();
        Line($"inline constexpr uint8 DefaultCurrencyDigits = {digits[""].ToString(CultureInfo.InvariantCulture)};");
        Line("inline constexpr CurrencyDigits CurrencyDigitsTable[] = {");
        foreach ((string code, int count) in digits.Where(entry => entry.Key.Length != 0))
        {
            Line($"    {{\"{code}\", {count.ToString(CultureInfo.InvariantCulture)}}},");
        }

        Line("};");
        Line();
        Line("// spaceAfter: a number that follows the symbol needs a space (the symbol ends with a letter); spaceBefore: a number");
        Line("// that precedes it does (it starts with a letter).");
        Line("struct CurrencySymbolText {");
        Line("    const char* text;");
        Line("    bool spaceAfter;");
        Line("    bool spaceBefore;");
        Line("};");
        Line();
        Line("inline constexpr CurrencySymbolText CurrencySymbolTexts[] = {");
        foreach (string symbol in symbols)
        {
            Line($"    {{{CString(symbol)}, {Flag(CurrencySymbolNeedsSpace(symbol, trailing: true))}, {Flag(CurrencySymbolNeedsSpace(symbol, trailing: false))}}},");
        }

        Line("};");
        Line();
        Line("// In a prefix or suffix, U+00A4 stands for the symbol and '-' for the minus sign.");
        Line("struct CurrencyFormat {");
        Line("    const char* prefix;");
        Line("    const char* suffix;");
        Line("    const char* negativePrefix;");
        Line("    const char* negativeSuffix;");
        Line("    const char* decimal;");
        Line("    const char* group;");
        Line("    uint8 primaryGrouping;");
        Line("    uint8 secondaryGrouping;");
        Line("};");
        Line();
        Line("inline constexpr CurrencyFormat CurrencyFormats[] = {");
        foreach (CurrencyFormat format in formats)
        {
            string[] strings = [format.Prefix, format.Suffix, format.NegativePrefix, format.NegativeSuffix, format.Decimal, format.Group];
            Line($"    {{{string.Join(", ", strings.Select(CString))}, {format.Primary}, {format.Secondary}}},");
        }

        Line("};");
        Line();
        Line("// A currency whose symbol is not its code or whose format is not the one of the profile. text and format index");
        Line("// CurrencySymbolTexts and CurrencyFormats. Each profile owns one range, sorted by code.");
        Line("struct CurrencyEntry {");
        Line("    char code[4];");
        Line("    uint16 text;");
        Line("    uint16 format;");
        Line("};");
        Line();
        Line("inline constexpr CurrencyEntry CurrencyEntries[] = {");
        foreach (CurrencyProfile profile in profiles.Where(profile => profile.Entries.Length != 0))
        {
            Line("    " + string.Join(", ", profile.Entries.Select(entry =>
                $"{{\"{entry.Code}\", {Index(symbols, entry.Symbol)}, {Index(formats, entry.Format)}}}")) + ",");
        }

        Line("};");
        Line();
        Line("struct CurrencyProfile {");
        Line("    uint16 format;");
        Line("    uint16 entryBegin;");
        Line("    uint16 entryCount;");
        Line("};");
        Line();
        Line("// Index 0 is the root (und) profile.");
        Line("inline constexpr CurrencyProfile CurrencyProfiles[] = {");
        int begin = 0;
        foreach (CurrencyProfile profile in profiles)
        {
            Line($"    {{{Index(formats, profile.Format)}, {begin.ToString(CultureInfo.InvariantCulture)}, {profile.Entries.Length.ToString(CultureInfo.InvariantCulture)}}},");
            begin += profile.Entries.Length;
        }

        if (begin > ushort.MaxValue)
        {
            throw new FormatException($"{LibraryName}: {begin} currency entries do not fit 16-bit offsets");
        }

        Line("};");
        Line($"inline constexpr usize CurrencyProfilesCount = {profiles.Count.ToString(CultureInfo.InvariantCulture)};");
        Line();
        EmitLocales(text, "CurrencyLocales", table.Select(pair => (pair.Key, indices[pair.Value.Profile])));
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::cldr");
        return text.ToString();
    }
}
