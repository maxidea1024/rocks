using System.Globalization;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 언어 규칙 표(<see cref="RulesOutputPath"/>)를 만든다(LZ4a): 기수·서수 복수 규칙을 C++ 함수로, 숫자 표기를 profile 표로,
/// locale 비교형 키에서 각 표 색인으로 가는 정렬된 표. 규칙 문법과 데이터 모양이 계약 밖이면 만들지 않는다
/// (<see cref="FormatException"/>). 설계: Docs/Design/Localization/05-Formatting.ko.md 5.5절 "LZ4a 구현 규칙".
/// </summary>
public static partial class CldrTables
{
    public const string RulesOutputPath = "Core/Source/Runtime/Localization/Private/CldrRules.generated.h";
    public const string RuleExamplesOutputPath = "Core/Source/Runtime/Localization/Tests/CldrRuleExamples.generated.h";

    private const string CoverageInput = "cldr-core/coverageLevels.json";
    private const string AvailableInput = "cldr-core/availableLocales.json";
    private const string PluralInput = "cldr-core/supplemental/plurals.json";
    private const string OrdinalInput = "cldr-core/supplemental/ordinals.json";
    private const string NumberingInput = "cldr-core/supplemental/numberingSystems.json";
    private const string NumbersDirectory = "cldr-numbers-full/main/";
    private const string NumbersFileName = "/numbers.json";
    private const string ModernCoverage = "modern";
    private const string PluralRulePrefix = "pluralRule-count-";
    private const string OtherCategory = "other";
    private const string DecimalPatternFraction = ".###";
    private const char PercentMark = '%';
    private const char NoBreakSpace = '\u00A0';
    private const string IntegerExamplesKeyword = "integer";
    private const string DecimalExamplesKeyword = "decimal";
    // C++ 시험이 TextNumber::Unsigned로 읽을 수 있는 정수 예시의 최대 자리 수다.
    private const int MaxExampleIntegerDigits = 19;
    private const int DigitCount = 10;
    private const int MaxGroupingDigits = 4;
    // 파일 목록 오류에 적는 최대 파일 수다.
    private const int MaxShownFiles = 8;
    // 나머지는 정수부 끝 18자리로 계산한다(C++ PluralOperands::iLow) — 나눗수가 이 수의 약수여야 같은 값이다.
    private const ulong ModuloBase = 1_000_000_000_000_000_000UL;
    private const int ModuloDigits = 18;
    // 예시 범위(a~b)가 이보다 길면 양 끝만 본다.
    private const int ExampleRangeLimit = 1000;

    // 판정 순서다(other는 마지막이고 조건이 없다). C++ PluralCategory와 같은 순서다.
    private static readonly string[] PluralCategories = ["zero", "one", "two", "few", "many", OtherCategory];
    private static readonly string[] PluralCategoryNames = ["Zero", "One", "Two", "Few", "Many", "Other"];
    private static readonly Regex RuleToken = new(@"\G\s*(\d+|\.\.|!=|=|%|,|[a-z]+)\s*", RegexOptions.CultureInvariant);

    /// <summary>원본에서 생성한 언어 규칙 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string GenerateRules(string root) => BuildRules(root).Rules;

    /// <summary>
    /// 시험 전용 헤더 텍스트다(<see cref="RuleExamplesOutputPath"/>): 규칙 묶음마다 대표 키의 CLDR 예시와 기대 범주, (CLDR id, 비교형 키) 쌍 전부.
    /// C++ 시험이 생성한 규칙 함수와 런타임 비교형 계산을 이것으로 확인한다.
    /// </summary>
    public static string GenerateRuleExamples(string root) => BuildRules(root).Examples;

    private static (string Rules, string Examples) BuildRules(string root)
    {
        string examples = "";
        string rules = Guarded(() => BuildRuleTexts(root, out examples));
        return (rules, examples);
    }

    private static string BuildRuleTexts(string root, out string examples)
    {
        using var sources = new Sources(root);
        Data tags = LoadTagData(sources);
        JsonElement coverage = sources.Load(CoverageInput).GetProperty("coverageLevels");
        JsonElement available = sources.Load(AvailableInput).GetProperty("availableLocales").GetProperty("full");
        JsonElement cardinal = Supplemental(sources.Load(PluralInput), PluralInput, sources.CldrVersion).GetProperty("plurals-type-cardinal");
        JsonElement ordinal = Supplemental(sources.Load(OrdinalInput), OrdinalInput, sources.CldrVersion).GetProperty("plurals-type-ordinal");
        JsonElement numbering = Supplemental(sources.Load(NumberingInput), NumberingInput, sources.CldrVersion).GetProperty("numberingSystems");

        var rules = new RuleData();
        rules.SkippedCardinal = BuildPluralTable(tags, cardinal, "cardinal", rules.Cardinal, rules.IdKeys);
        rules.SkippedOrdinal = BuildPluralTable(tags, ordinal, "ordinal", rules.Ordinal, rules.IdKeys);

        SortedSet<string> locales = ModernLocales(coverage, available);
        CheckVendoredMain(sources, locales, NumbersDirectory, NumbersFileName, CurrenciesFileName);
        foreach (string locale in locales)
        {
            // numbers.json에는 판 표기가 없다 — manifest 해시가 같은 release임을 보장한다.
            string name = NumbersDirectory + locale + NumbersFileName;
            JsonElement main = sources.Load(name).GetProperty("main").GetProperty(locale);
            NumberProfile profile = BuildNumberProfile(locale, main.GetProperty("numbers"), numbering);
            if (locale == RootLanguage)
            {
                rules.RootNumbers = profile;
                continue;
            }

            string key = MatchKey(tags, locale)
                ?? throw new FormatException($"{LibraryName}: number locale {locale} has no likely subtags");
            AddKeyed(rules.NumberLocales, key, (locale, profile), "number locale");
            rules.IdKeys[locale] = key;
        }

        if (rules.RootNumbers is null)
        {
            throw new FormatException($"{LibraryName}: the root (und) numbers.json is missing");
        }

        examples = EmitRuleExamples(sources, rules);
        return EmitRules(sources, rules);
    }

    /// <summary>
    /// CLDR 복수 규칙 조건 하나를 읽는다(UTS #35 가운데 CLDR 49가 쓰는 문법 — or·and, =·!=, 범위 a..b, 목록, %, 피연산자 n·i·v·w·f·t·e·c).
    /// 빈 조건은 늘 참이다(other). 문법 밖 낱말이나 10^18의 약수가 아닌 나눗수는 <see cref="FormatException"/>이다.
    /// </summary>
    public static void CheckPluralCondition(string condition) => _ = ParseCondition(condition, "rule");

    /// <summary>
    /// decimalFormats standard 패턴의 묶음 크기(primary, secondary)다. <c>#,##0.###</c>는 (3, 3), <c>#,##,##0.###</c>는 (3, 2)다.
    /// 묶음 기호가 없거나, 앞뒤 글자·<c>;</c>가 있거나, 소수부가 <c>.###</c>가 아니면 <see cref="FormatException"/>이다.
    /// </summary>
    public static (int Primary, int Secondary) ParseDecimalPattern(string pattern)
    {
        if (!pattern.EndsWith(DecimalPatternFraction, StringComparison.Ordinal))
        {
            throw new FormatException($"{LibraryName}: number pattern {pattern} does not end with {DecimalPatternFraction}");
        }

        return ParseGrouping(pattern, pattern[..^DecimalPatternFraction.Length]);
    }

    /// <summary>
    /// percentFormats standard 패턴을 숫자 자리의 앞 글자·뒤 글자와 묶음 크기로 나눈다. <c>#,##0%</c>는 ("", "%", 3, 3), <c>% #,##0</c>는
    /// ("% ", "", 3, 3)다. 기호 <c>%</c>가 앞이나 뒤에 하나만 있고 그 밖에는 비분리 공백(U+00A0)만 받는다. 아니면 <see cref="FormatException"/>이다.
    /// </summary>
    public static (string Prefix, string Suffix, int Primary, int Secondary) ParsePercentPattern(string pattern)
    {
        int first = pattern.IndexOfAny(['#', '0']);
        int last = pattern.LastIndexOfAny(['#', '0']);
        string affixes = first < 0 ? "" : pattern[..first] + pattern[(last + 1)..];
        if (affixes.Count(character => character == PercentMark) != 1 ||
            affixes.Any(character => character is not PercentMark and not NoBreakSpace))
        {
            throw new FormatException($"{LibraryName}: percent pattern {pattern} needs one percent sign around a plain number");
        }

        (int primary, int secondary) = ParseGrouping(pattern, pattern[first..(last + 1)]);
        return (pattern[..first], pattern[(last + 1)..], primary, secondary);
    }

    // 정수부 패턴(#,##0)의 묶음 크기다. pattern은 오류에 적는 전체 패턴이다.
    private static (int Primary, int Secondary) ParseGrouping(string pattern, string integer)
    {
        if (integer.Length == 0 || integer[^1] != '0' || !integer.All(character => character is '#' or '0' or ','))
        {
            throw new FormatException($"{LibraryName}: number pattern {pattern} is not a plain grouped number");
        }

        string[] groups = integer.Split(',');
        if (groups.Length < 2 || groups.Any(group => group.Length == 0))
        {
            throw new FormatException($"{LibraryName}: number pattern {pattern} has no grouping");
        }

        int primary = groups[^1].Length;
        int secondary = groups.Length >= 3 ? groups[^2].Length : primary;
        if (primary > MaxGroupingDigits || secondary > MaxGroupingDigits)
        {
            throw new FormatException($"{LibraryName}: number pattern {pattern} groups more than {MaxGroupingDigits} digits");
        }

        return (primary, secondary);
    }

    /// <summary>
    /// 숫자 체계의 숫자 열(<c>_digits</c>)이 연속한 10 코드 포인트이고 UTF-8 길이가 모두 같은지 본다. 그 UTF-8 byte 수를 돌려준다.
    /// 아니면 <see cref="FormatException"/>이다.
    /// </summary>
    public static int CheckDigits(string system, string digits)
    {
        int[] points = digits.EnumerateRunes().Select(rune => rune.Value).ToArray();
        if (points.Length != DigitCount || points.Where((point, index) => point != points[0] + index).Any())
        {
            throw new FormatException($"{LibraryName}: numbering system {system} digits are not {DigitCount} consecutive code points");
        }

        int bytes = new Rune(points[0]).Utf8SequenceLength;
        if (points.Any(point => new Rune(point).Utf8SequenceLength != bytes))
        {
            throw new FormatException($"{LibraryName}: numbering system {system} digits have different UTF-8 lengths");
        }

        return bytes;
    }

    private sealed record Relation(char Operand, ulong Modulus, bool Equal, (ulong Low, ulong High)[] Ranges);

    // or로 묶은 and 목록이다. 빈 목록은 늘 참(other)이다.
    private sealed record Condition(Relation[][] AnyOf, string Text);

    private sealed record PluralSet(Condition?[] Conditions)
    {
        public string Key => string.Join('|', Conditions.Select(condition => condition?.Text ?? "-"));
    }

    private sealed record NumberProfile(string Digits, int DigitBytes, int Primary, int Secondary, int MinimumGrouping,
        string Decimal, string Group, string Minus, string TimeSeparator, string NaN, string Infinity, string PercentPrefix, string PercentSuffix, int PercentPrimary,
        int PercentSecondary);

    private sealed record Operands(ulong I, ulong ILow, ulong V, ulong W, ulong F, ulong T)
    {
        public bool Integer => F == 0;
    }

    // 기수 또는 서수 규칙 표 하나다. Examples는 묶음 색인마다 그 묶음을 처음 낸 언어의 예시(범위는 양 끝)다.
    private sealed class PluralTable
    {
        public readonly List<PluralSet> Sets = [];
        public readonly SortedDictionary<string, (string Id, int Index)> Locales = new(StringComparer.Ordinal);
        public readonly Dictionary<int, List<(int Category, string Value)>> Examples = [];
    }

    private sealed class RuleData
    {
        public readonly PluralTable Cardinal = new();
        public readonly PluralTable Ordinal = new();
        public readonly SortedDictionary<string, string> IdKeys = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, (string Id, NumberProfile Profile)> NumberLocales = new(StringComparer.Ordinal);
        public NumberProfile? RootNumbers;
        public int SkippedCardinal;
        public int SkippedOrdinal;
    }

    // coverage가 modern인 언어(첫 subtag)의 full locale 전부와 und다.
    private static SortedSet<string> ModernLocales(JsonElement coverage, JsonElement available)
    {
        var languages = new HashSet<string>(StringComparer.Ordinal);
        foreach (JsonProperty entry in coverage.EnumerateObject())
        {
            if (Text(entry.Value) == ModernCoverage)
            {
                languages.Add(entry.Name.Split('-')[0]);
            }
        }

        var locales = new SortedSet<string>(StringComparer.Ordinal) { RootLanguage };
        foreach (JsonElement entry in available.EnumerateArray())
        {
            string locale = Text(entry);
            if (languages.Contains(locale.Split('-')[0]))
            {
                locales.Add(locale);
            }
        }

        return locales;
    }

    // manifest의 locale 파일(directory/<locale>/fileName — 폴더마다 fileNames 전부) 목록이 고른 locale과 정확히 같아야 한다(빠지거나 남는 파일이 없다).
    private static void CheckVendoredMain(Sources sources, SortedSet<string> locales, string directory, params string[] fileNames)
    {
        var expected = locales.SelectMany(locale => fileNames.Select(fileName => directory + locale + fileName)).ToHashSet(StringComparer.Ordinal);
        var listed = sources.Manifest.Files.Keys.Where(name => name.StartsWith(directory, StringComparison.Ordinal))
            .ToHashSet(StringComparer.Ordinal);
        string[] missing = expected.Except(listed).Order(StringComparer.Ordinal).ToArray();
        string[] extra = listed.Except(expected).Order(StringComparer.Ordinal).ToArray();
        if (missing.Length != 0 || extra.Length != 0)
        {
            throw new FormatException(
                $"{LibraryName}: vendored files of {directory} differ from the modern locales (missing: {FirstNames(missing)}; extra: {FirstNames(extra)})");
        }
    }

    private static string FirstNames(string[] names) =>
        string.Join(", ", names.Take(MaxShownFiles)) + (names.Length > MaxShownFiles ? $" and {names.Length - MaxShownFiles} more" : "");

    private static NumberProfile BuildNumberProfile(string locale, JsonElement numbers, JsonElement numbering)
    {
        string system = Text(numbers.GetProperty("defaultNumberingSystem"));
        if (!numbering.TryGetProperty(system, out JsonElement entry) || Text(entry.GetProperty("_type")) != "numeric")
        {
            throw new FormatException($"{LibraryName}: {locale} uses numbering system {system}, which is not a numeric system");
        }

        string digits = Text(entry.GetProperty("_digits"));
        int digitBytes = CheckDigits(system, digits);
        if (!numbers.TryGetProperty("symbols-numberSystem-" + system, out JsonElement symbols) ||
            !numbers.TryGetProperty("decimalFormats-numberSystem-" + system, out JsonElement formats) ||
            !numbers.TryGetProperty("percentFormats-numberSystem-" + system, out JsonElement percents))
        {
            throw new FormatException($"{LibraryName}: {locale} has no symbols, decimal formats or percent formats for {system}");
        }

        (int primary, int secondary) = ParseDecimalPattern(Text(formats.GetProperty("standard")));
        string minimumText = Text(numbers.GetProperty("minimumGroupingDigits"));
        if (!int.TryParse(minimumText, NumberStyles.None, CultureInfo.InvariantCulture, out int minimum) || minimum is < 1 or > MaxGroupingDigits)
        {
            throw new FormatException($"{LibraryName}: {locale} minimumGroupingDigits {minimumText} is out of range");
        }

        string Symbol(string name)
        {
            string value = Text(symbols.GetProperty(name));
            return value.Length != 0 ? value : throw new FormatException($"{LibraryName}: {locale} symbol {name} is empty");
        }

        (string prefix, string suffix, int percentPrimary, int percentSecondary) = ParsePercentPattern(Text(percents.GetProperty("standard")));
        string Sign(string affix) => affix.Replace(PercentMark.ToString(), Symbol("percentSign"), StringComparison.Ordinal);
        return new NumberProfile(digits, digitBytes, primary, secondary, minimum, Symbol("decimal"), Symbol("group"), Symbol("minusSign"),
            Symbol("timeSeparator"), Symbol("nan"), Symbol("infinity"), Sign(prefix), Sign(suffix), percentPrimary, percentSecondary);
    }

    // 언어(또는 locale) 키마다 규칙 묶음을 읽고, 같은 묶음은 하나로 두며, und는 색인 0(other만)이어야 한다.
    // likely subtags에 없는 언어는 런타임 사슬이 닿지 않으므로(Unsupported) 넣지 않고 센다.
    // 돌려주는 값은 넣지 않은 언어 수다.
    private static int BuildPluralTable(Data tags, JsonElement table, string kind, PluralTable output, SortedDictionary<string, string> idKeys)
    {
        int skipped = 0;
        var indices = new Dictionary<string, int>(StringComparer.Ordinal);
        var rootSet = new PluralSet(new Condition?[PluralCategories.Length - 1]);
        output.Sets.Add(rootSet);
        indices[rootSet.Key] = 0;
        bool sawRoot = false;
        foreach (JsonProperty language in table.EnumerateObject())
        {
            var examples = new List<(int Category, string Value)>();
            PluralSet set = ReadPluralSet(language, kind, examples);
            if (language.Name == RootLanguage)
            {
                if (set.Key != rootSet.Key)
                {
                    throw new FormatException($"{LibraryName}: the root {kind} rules are not other-only");
                }

                output.Examples[0] = examples;
                sawRoot = true;
                continue;
            }

            string? key = MatchKey(tags, language.Name);
            if (key is null)
            {
                ++skipped;
                continue;
            }

            if (!indices.TryGetValue(set.Key, out int index))
            {
                index = output.Sets.Count;
                output.Sets.Add(set);
                indices[set.Key] = index;
                output.Examples[index] = examples;
            }

            AddKeyed(output.Locales, key, (language.Name, index), kind + " rules");
            idKeys[language.Name] = key;
        }

        if (!sawRoot)
        {
            throw new FormatException($"{LibraryName}: the root (und) {kind} rules are missing");
        }

        return skipped;
    }

    // testExamples에는 C++ 시험용 예시(범위는 양 끝, 정수는 MaxExampleIntegerDigits자리까지)를 넣는다.
    private static PluralSet ReadPluralSet(JsonProperty language, string kind, List<(int Category, string Value)> testExamples)
    {
        var conditions = new Condition?[PluralCategories.Length - 1];
        var examples = new List<(int Category, string Text)>();
        bool sawOther = false;
        foreach (JsonProperty rule in language.Value.EnumerateObject())
        {
            if (!rule.Name.StartsWith(PluralRulePrefix, StringComparison.Ordinal))
            {
                throw new FormatException($"{LibraryName}: {kind} rules of {language.Name} have the member {rule.Name}");
            }

            string category = rule.Name[PluralRulePrefix.Length..];
            int index = Array.IndexOf(PluralCategories, category);
            if (index < 0)
            {
                throw new FormatException($"{LibraryName}: {kind} rules of {language.Name} use the category {category}");
            }

            string text = Text(rule.Value);
            int at = text.IndexOf('@', StringComparison.Ordinal);
            string condition = (at < 0 ? text : text[..at]).Trim();
            examples.Add((index, at < 0 ? "" : text[at..]));
            if (category == OtherCategory)
            {
                if (condition.Length != 0)
                {
                    throw new FormatException($"{LibraryName}: {kind} rule other of {language.Name} has a condition");
                }

                sawOther = true;
                continue;
            }

            conditions[index] = ParseCondition(condition, $"{kind} rule {category} of {language.Name}");
        }

        if (!sawOther)
        {
            throw new FormatException($"{LibraryName}: {kind} rules of {language.Name} have no other category");
        }

        var set = new PluralSet(conditions);
        foreach ((int category, string text) in examples)
        {
            foreach (string value in ExampleValues(text, enumerate: false))
            {
                if (value.Contains('.') || value.Length <= MaxExampleIntegerDigits)
                {
                    testExamples.Add((category, value));
                }
            }

            foreach (string value in ExampleValues(text, enumerate: true))
            {
                int chosen = Evaluate(set, OperandsOf(value));
                if (chosen != category)
                {
                    throw new FormatException(
                        $"{LibraryName}: {kind} example {value} of {language.Name} {PluralCategories[category]} evaluates to {PluralCategories[chosen]}");
                }
            }
        }

        return set;
    }

    // 예시 목록(@integer ..., @decimal ...)의 값이다. 지수 표기(c·e)와 말줄임은 건너뛴다. 범위는 enumerate이고 정수 범위가
    // ExampleRangeLimit 이하일 때만 모든 값을, 아니면 양 끝만 낸다.
    private static IEnumerable<string> ExampleValues(string text, bool enumerate)
    {
        foreach (string part in text.Split(['@', ','], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            string item = part;
            foreach (string keyword in new[] { IntegerExamplesKeyword, DecimalExamplesKeyword })
            {
                if (item.StartsWith(keyword, StringComparison.Ordinal))
                {
                    item = item[keyword.Length..].Trim();
                }
            }

            if (item.Length == 0 || item == "…" || item == "..." || item.Contains('c') || item.Contains('e'))
            {
                continue;
            }

            int tilde = item.IndexOf('~', StringComparison.Ordinal);
            if (tilde < 0)
            {
                yield return item;
                continue;
            }

            string low = item[..tilde];
            string high = item[(tilde + 1)..];
            if (enumerate && !low.Contains('.'))
            {
                ulong first = ulong.Parse(low, CultureInfo.InvariantCulture);
                ulong last = ulong.Parse(high, CultureInfo.InvariantCulture);
                if (last - first <= ExampleRangeLimit)
                {
                    for (ulong value = first; value <= last; ++value)
                    {
                        yield return value.ToString(CultureInfo.InvariantCulture);
                    }

                    continue;
                }
            }

            yield return low;
            yield return high;
        }
    }

    // 표시 문자열(부호 없는 십진)의 CLDR 피연산자다. 정수부가 uint64를 넘으면 i는 최댓값으로 포화한다.
    private static Operands OperandsOf(string value)
    {
        int point = value.IndexOf('.', StringComparison.Ordinal);
        string integer = point < 0 ? value : value[..point];
        string fraction = point < 0 ? "" : value[(point + 1)..];
        BigInteger whole = BigInteger.Parse(integer, CultureInfo.InvariantCulture);
        ulong i = whole > ulong.MaxValue ? ulong.MaxValue : (ulong)whole;
        ulong iLow = (ulong)(whole % ModuloBase);
        string trimmed = fraction.TrimEnd('0');
        ulong f = fraction.Length == 0 ? 0 : ulong.Parse(fraction, CultureInfo.InvariantCulture);
        ulong t = trimmed.Length == 0 ? 0 : ulong.Parse(trimmed, CultureInfo.InvariantCulture);
        return new Operands(i, iLow, (ulong)fraction.Length, (ulong)trimmed.Length, f, t);
    }

    private static int Evaluate(PluralSet set, Operands operands)
    {
        for (int category = 0; category < set.Conditions.Length; ++category)
        {
            Condition? condition = set.Conditions[category];
            if (condition is not null && condition.AnyOf.Any(all => all.All(relation => Holds(relation, operands))))
            {
                return category;
            }
        }

        return PluralCategories.Length - 1;
    }

    private static bool Holds(Relation relation, Operands operands)
    {
        if (relation.Operand == 'n' && !operands.Integer)
        {
            return !relation.Equal; // 정수가 아닌 n은 어떤 값·범위와도 같지 않다(UTS #35).
        }

        ulong value = relation.Operand switch
        {
            'n' or 'i' => relation.Modulus == 0 ? operands.I : operands.ILow % relation.Modulus,
            'v' => operands.V,
            'w' => operands.W,
            'f' => operands.F,
            't' => operands.T,
            _ => 0,
        };
        if (relation.Modulus != 0 && relation.Operand is 'v' or 'w' or 'f' or 't')
        {
            value %= relation.Modulus;
        }

        bool matched = relation.Ranges.Any(range => value >= range.Low && value <= range.High);
        return matched == relation.Equal;
    }

    private static Condition ParseCondition(string text, string source)
    {
        var tokens = new List<string>();
        int position = 0;
        while (position < text.Length)
        {
            Match match = RuleToken.Match(text, position);
            if (!match.Success || match.Length == 0)
            {
                throw new FormatException($"{LibraryName}: {source} has an unexpected character at {position} in '{text}'");
            }

            tokens.Add(match.Groups[1].Value);
            position += match.Length;
        }

        int next = 0;
        string Peek() => next < tokens.Count ? tokens[next] : "";
        string Take(string expected)
        {
            string token = Peek();
            if (expected.Length != 0 && token != expected)
            {
                throw new FormatException($"{LibraryName}: {source} expects '{expected}' but has '{token}' in '{text}'");
            }

            ++next;
            return token;
        }

        ulong Number()
        {
            string token = Take("");
            return token.All(char.IsAsciiDigit) && token.Length != 0 && ulong.TryParse(token, NumberStyles.None, CultureInfo.InvariantCulture, out ulong value)
                ? value
                : throw new FormatException($"{LibraryName}: {source} expects a number but has '{token}' in '{text}'");
        }

        Relation ParseRelation()
        {
            string operand = Take("");
            if (operand.Length != 1 || "nivwftec".IndexOf(operand[0], StringComparison.Ordinal) < 0)
            {
                throw new FormatException($"{LibraryName}: {source} uses the unsupported word '{operand}' in '{text}'");
            }

            ulong modulus = 0;
            if (Peek() == "%")
            {
                Take("%");
                modulus = Number();
                if (modulus == 0 || ModuloBase % modulus != 0)
                {
                    throw new FormatException($"{LibraryName}: {source} divisor {modulus} does not divide 10^{ModuloDigits} in '{text}'");
                }
            }

            string comparison = Take("");
            if (comparison is not ("=" or "!="))
            {
                throw new FormatException($"{LibraryName}: {source} uses the unsupported word '{comparison}' in '{text}'");
            }

            var ranges = new List<(ulong, ulong)>();
            do
            {
                if (ranges.Count != 0)
                {
                    Take(",");
                }

                ulong low = Number();
                ulong high = low;
                if (Peek() == "..")
                {
                    Take("..");
                    high = Number();
                    if (high < low)
                    {
                        throw new FormatException($"{LibraryName}: {source} has the empty range {low}..{high} in '{text}'");
                    }
                }

                ranges.Add((low, high));
            }
            while (Peek() == ",");

            return new Relation(operand[0], modulus, comparison == "=", ranges.ToArray());
        }

        var anyOf = new List<Relation[]>();
        if (tokens.Count == 0)
        {
            return new Condition([], "");
        }

        do
        {
            if (anyOf.Count != 0)
            {
                Take("or");
            }

            var all = new List<Relation> { ParseRelation() };
            while (Peek() == "and")
            {
                Take("and");
                all.Add(ParseRelation());
            }

            anyOf.Add(all.ToArray());
        }
        while (Peek() == "or");

        if (next != tokens.Count)
        {
            throw new FormatException($"{LibraryName}: {source} uses the unsupported word '{Peek()}' in '{text}'");
        }

        return new Condition(anyOf.ToArray(), string.Join(' ', tokens));
    }

    /// <summary>정렬 표 생성기(<see cref="CollationTables"/>)가 쓰는 비교형 키 계산과 정렬만의 부모 언어(parentLocales의 collations)다.</summary>
    internal static (Func<string, string?> MatchKey, IReadOnlyDictionary<string, string> Parents) LoadCollationTags(string root)
    {
        using var sources = new Sources(root);
        Data data = LoadTagData(sources);
        var parents = new SortedDictionary<string, string>(StringComparer.Ordinal);
        JsonElement collations = Supplemental(sources.Load(ParentInput), ParentInput, sources.CldrVersion).GetProperty("parentLocales")
            .GetProperty("collations");
        foreach (JsonProperty entry in collations.EnumerateObject())
        {
            parents.Add(entry.Name, Text(entry.Value));
        }

        return (id => MatchKey(data, id), parents);
    }

    // CLDR id의 비교형 키다(런타임 CultureTag::Parse의 별칭 → CultureMatchForm과 같은 계산). likely subtags에 없으면 null이다.
    private static string? MatchKey(Data data, string id)
    {
        string[] parts = id.Split('-');
        string language = parts[0];
        CheckLanguage(language, id);
        string script = "";
        string region = "";
        int index = 1;
        if (index < parts.Length && parts[index].Length == ScriptLetters && char.IsAsciiLetter(parts[index][0]))
        {
            script = parts[index++];
        }

        if (index < parts.Length && (parts[index].Length == 2 || (parts[index].Length == 3 && parts[index].All(char.IsAsciiDigit))))
        {
            region = parts[index++];
            CheckRegion(region, id);
        }

        string[] variants = parts[index..].Select(variant => variant.ToLowerInvariant()).Order(StringComparer.Ordinal).ToArray();
        if (data.LanguageAliases.TryGetValue(language, out Tag? alias))
        {
            language = alias.Language;
            script = script.Length != 0 ? script : alias.Script;
            region = region.Length != 0 ? region : alias.Region;
        }

        if (region.Length != 0 && data.TerritoryAliases.TryGetValue(region, out string? replaced))
        {
            region = replaced;
        }

        if (script.Length == 0)
        {
            Tag? likely = null;
            if (region.Length != 0)
            {
                data.Likely.TryGetValue(language + "-" + region, out likely);
            }

            if (likely is null && !data.Likely.TryGetValue(language, out likely))
            {
                return null;
            }

            script = likely.Script;
        }

        return string.Join('-', new[] { language, script, region }.Concat(variants).Where(part => part.Length != 0));
    }

    // 비교형이 같은 두 id는 내용이 같을 때만 하나로 둔다.
    private static void AddKeyed<TValue>(SortedDictionary<string, (string Id, TValue Value)> table, string key, (string Id, TValue Value) entry,
        string what)
    {
        if (table.TryGetValue(key, out (string Id, TValue Value) existing))
        {
            if (!EqualityComparer<TValue>.Default.Equals(existing.Value, entry.Value))
            {
                throw new FormatException($"{LibraryName}: {what} {existing.Id} and {entry.Id} share the key {key} with different data");
            }

            return;
        }

        table.Add(key, entry);
    }

    private static string EmitRules(Sources sources, RuleData rules)
    {
        var profiles = new List<NumberProfile> { rules.RootNumbers! };
        var profileIndex = new Dictionary<NumberProfile, int> { [rules.RootNumbers!] = 0 };
        foreach ((string _, NumberProfile profile) in rules.NumberLocales.Values)
        {
            if (!profileIndex.ContainsKey(profile))
            {
                profileIndex[profile] = profiles.Count;
                profiles.Add(profile);
            }
        }

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {sources.CldrVersion}, generator version {GeneratorVersion}. Source SHA-256:");
        EmitSourceHashes(text, sources, NumbersDirectory, NumbersFileName);
        Line($"// Cardinal rule sets {rules.Cardinal.Sets.Count} for {rules.Cardinal.Locales.Count} keys ({rules.SkippedCardinal} languages without likely subtags left out),");
        Line($"// ordinal rule sets {rules.Ordinal.Sets.Count} for {rules.Ordinal.Locales.Count} keys ({rules.SkippedOrdinal} left out),");
        Line($"// number profiles {profiles.Count} for {rules.NumberLocales.Count} keys.");
        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line("#include <Localization/CultureRules.h>");
        Line();
        Line("namespace rocks::detail::cldr {");
        Line();
        Line("// clang-format off");
        Line("// CLDR plural operands of the shown number (UTS #35); e = c = 0 because Rocks has no exponent form.");
        Line("struct PluralOperands {");
        Line("    uint64 i;     // integer digits, saturated at the uint64 maximum");
        Line($"    uint64 iLow;  // integer digits modulo 10^{ModuloDigits} (every rule divisor divides it)");
        Line("    uint64 v;     // shown fraction digits");
        Line("    uint64 w;     // shown fraction digits without trailing zeros");
        Line("    uint64 f;     // shown fraction digits as a number");
        Line("    uint64 t;     // shown fraction digits without trailing zeros as a number");
        Line("    bool integer; // f == 0 (n is an integer)");
        Line("};");
        Line();
        Line("using PluralRule = PluralCategory (*)(const PluralOperands&) noexcept;");
        Line();
        Line("struct PluralRuleSet {");
        Line("    PluralRule rule;");
        Line("    const PluralCategory* categories;");
        Line("    uint8 categoryCount;");
        Line("};");
        Line();
        Line("// Sorted by key bytes. The key is the CLDR id in match form (CultureMatchForm).");
        Line("struct LocaleIndex {");
        Line("    const char* key;");
        Line("    uint16 index;");
        Line("};");
        Line();
        Line("// Digits are ten UTF-8 sequences of digitBytes bytes each, zero first.");
        Line("struct NumberProfile {");
        Line("    const char* digits;");
        Line("    uint8 digitBytes;");
        Line("    uint8 primaryGrouping;");
        Line("    uint8 secondaryGrouping;");
        Line("    uint8 minimumGroupingDigits;");
        Line("    const char* decimal;");
        Line("    const char* group;");
        Line("    const char* minus;");
        Line("    const char* timeSeparator;");
        Line("    const char* nan;");
        Line("    const char* infinity;");
        Line("    const char* percentPrefix;");
        Line("    const char* percentSuffix;");
        Line("    uint8 percentPrimaryGrouping;");
        Line("    uint8 percentSecondaryGrouping;");
        Line("};");
        Line();
        EmitPluralSets(text, "Cardinal", rules.Cardinal.Sets);
        EmitPluralSets(text, "Ordinal", rules.Ordinal.Sets);
        EmitLocales(text, "CardinalLocales", rules.Cardinal.Locales.Select(pair => (pair.Key, pair.Value.Index)));
        EmitLocales(text, "OrdinalLocales", rules.Ordinal.Locales.Select(pair => (pair.Key, pair.Value.Index)));
        Line("// Index 0 is the root (und) profile.");
        Line("inline constexpr NumberProfile NumberProfiles[] = {");
        foreach (NumberProfile profile in profiles)
        {
            Line($"    {{{CString(profile.Digits)}, {profile.DigitBytes}, {profile.Primary}, {profile.Secondary}, {profile.MinimumGrouping}, " +
                 $"{CString(profile.Decimal)}, {CString(profile.Group)}, {CString(profile.Minus)}, {CString(profile.TimeSeparator)}, {CString(profile.NaN)}, {CString(profile.Infinity)}, " +
                 $"{CString(profile.PercentPrefix)}, {CString(profile.PercentSuffix)}, {profile.PercentPrimary}, {profile.PercentSecondary}}},");
        }

        Line("};");
        Line($"inline constexpr usize NumberProfilesCount = {profiles.Count.ToString(CultureInfo.InvariantCulture)};");
        Line();
        EmitLocales(text, "NumberLocales", rules.NumberLocales.Select(pair => (pair.Key, profileIndex[pair.Value.Profile])));
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::cldr");
        return text.ToString();
    }

    // 시험 전용 헤더다. 규칙 묶음마다 숫자 profile도 있는 첫 키(Find가 성공한다)를 대표로 고르고, 없는 묶음은 수만 적는다.
    private static string EmitRuleExamples(Sources sources, RuleData rules)
    {
        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        var rows = new List<string>();
        var uncovered = new List<string>();
        foreach ((string label, string kind, PluralTable table) in new[] { ("cardinal", "false", rules.Cardinal), ("ordinal", "true", rules.Ordinal) })
        {
            for (int index = 0; index < table.Sets.Count; ++index)
            {
                string? key = table.Locales.Where(pair => pair.Value.Index == index && rules.NumberLocales.ContainsKey(pair.Key))
                    .Select(pair => pair.Key).FirstOrDefault();
                if (key is null)
                {
                    uncovered.Add($"{label} {index}");
                    continue;
                }

                foreach ((int category, string value) in table.Examples[index])
                {
                    rows.Add($"    {{\"{key}\", {kind}, \"{value}\", PluralCategory::{PluralCategoryNames[category]}}},");
                }
            }
        }

        string uncoveredText = string.Join(", ", uncovered);
        if (uncovered.Count == 0)
        {
            uncoveredText = "none";
        }

        Line("// Generated file (tests only). Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {sources.CldrVersion}, generator version {GeneratorVersion}. Rule sets without a key that also has number data");
        AppendComment(text, "// ", $"(checked only by the generator's own example check): {uncoveredText}.");
        Line("#pragma once");
        Line();
        Line("#include <Base/Types.h>");
        Line("#include <Localization/CultureRules.h>");
        Line();
        Line("namespace rocks::detail::cldr_test {");
        Line();
        Line("// clang-format off");
        Line("// A CLDR plural example: the representative key, ordinal or cardinal, the example as written (its fraction");
        Line("// digits are the shown digits) and the category CLDR gives it.");
        Line("struct RuleExample {");
        Line("    const char* key;");
        Line("    bool ordinal;");
        Line("    const char* value;");
        Line("    PluralCategory category;");
        Line("};");
        Line();
        Line("inline constexpr RuleExample RuleExamples[] = {");
        rows.ForEach(row => Line(row));
        Line("};");
        Line($"inline constexpr usize RuleExamplesCount = {rows.Count.ToString(CultureInfo.InvariantCulture)};");
        Line();
        Line("// Every CLDR id put in a table and its key (match form), sorted by id.");
        Line("struct IdKey {");
        Line("    const char* id;");
        Line("    const char* key;");
        Line("};");
        Line();
        Line("inline constexpr IdKey IdKeys[] = {");
        foreach ((string id, string key) in rules.IdKeys)
        {
            Line($"    {{\"{id}\", \"{key}\"}},");
        }

        Line("};");
        Line($"inline constexpr usize IdKeysCount = {rules.IdKeys.Count.ToString(CultureInfo.InvariantCulture)};");
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::cldr_test");
        return text.ToString();
    }

    private static void EmitPluralSets(StringBuilder text, string kind, List<PluralSet> sets)
    {
        for (int index = 0; index < sets.Count; ++index)
        {
            PluralSet set = sets[index];
            string[] categories = Enumerable.Range(0, PluralCategories.Length)
                .Where(category => category == PluralCategories.Length - 1 || set.Conditions[category] is not null)
                .Select(category => "PluralCategory::" + PluralCategoryNames[category]).ToArray();
            text.Append($"inline constexpr PluralCategory {kind}Categories{index}[] = {{{string.Join(", ", categories)}}};\n");
            // 늘 거짓인 조건(e·c 비교뿐)은 판정에 쓰지 않는다.
            var branches = new List<(int Category, Condition Condition, string Expression)>();
            for (int category = 0; category < set.Conditions.Length; ++category)
            {
                Condition? condition = set.Conditions[category];
                string? expression = condition is null ? null : ConditionExpression(condition);
                if (expression is not null)
                {
                    branches.Add((category, condition!, expression));
                }
            }

            bool usesOperands = branches.Any(branch => branch.Expression.Contains("o.", StringComparison.Ordinal));
            string parameter = "const PluralOperands&";
            if (usesOperands)
            {
                parameter += " o";
            }

            text.Append($"inline PluralCategory {kind}Rule{index}({parameter}) noexcept {{\n");
            foreach ((int category, Condition condition, string expression) in branches)
            {
                text.Append($"    // {condition.Text}\n");
                text.Append($"    if ({expression}) {{\n");
                text.Append($"        return PluralCategory::{PluralCategoryNames[category]};\n");
                text.Append("    }\n\n");
            }

            text.Append("    return PluralCategory::Other;\n}\n\n");
        }

        text.Append($"inline constexpr PluralRuleSet {kind}RuleSets[] = {{\n");
        for (int index = 0; index < sets.Count; ++index)
        {
            int count = 1 + sets[index].Conditions.Count(condition => condition is not null);
            text.Append($"    {{{kind}Rule{index}, {kind}Categories{index}, {count}}},\n");
        }

        text.Append("};\n");
        text.Append($"inline constexpr usize {kind}RuleSetsCount = {sets.Count.ToString(CultureInfo.InvariantCulture)};\n\n");
    }

    // C++ 조건식이다. e·c 비교는 생성 때 상수로 풀어 지운다. 늘 거짓이면 null, 늘 참이면 "true"다.
    private static string? ConditionExpression(Condition condition)
    {
        var alternatives = new List<string>();
        foreach (Relation[] all in condition.AnyOf)
        {
            var terms = new List<string>();
            bool alwaysFalse = false;
            foreach (Relation relation in all)
            {
                if (relation.Operand is 'e' or 'c')
                {
                    bool holds = relation.Ranges.Any(range => range.Low == 0) == relation.Equal;
                    alwaysFalse |= !holds;
                    continue;
                }

                terms.Add(RelationExpression(relation));
            }

            if (alwaysFalse)
            {
                continue;
            }

            if (terms.Count == 0)
            {
                return "true";
            }

            alternatives.Add(terms.Count == 1 ? terms[0] : "(" + string.Join(" && ", terms) + ")");
        }

        return alternatives.Count == 0 ? null : string.Join(" || ", alternatives);
    }

    private static string RelationExpression(Relation relation)
    {
        string value = relation.Operand switch
        {
            'n' or 'i' => relation.Modulus == 0 ? "o.i" : $"o.iLow % {Literal(relation.Modulus)}",
            _ => relation.Modulus == 0 ? $"o.{relation.Operand}" : $"o.{relation.Operand} % {Literal(relation.Modulus)}",
        };
        string RangeExpression((ulong Low, ulong High) range)
        {
            if (range.Low == range.High)
            {
                return $"{value} == {Literal(range.Low)}";
            }

            // 0 이상은 부호 없는 값에 늘 참이라 쓰지 않는다(-Wtautological-unsigned-zero-compare).
            if (range.Low == 0)
            {
                return $"{value} <= {Literal(range.High)}";
            }

            return $"({value} >= {Literal(range.Low)} && {value} <= {Literal(range.High)})";
        }

        string matched = string.Join(" || ", relation.Ranges.Select(RangeExpression));
        if (relation.Ranges.Length > 1)
        {
            matched = "(" + matched + ")";
        }

        if (relation.Operand == 'n')
        {
            matched = $"(o.integer && {matched})";
        }

        return relation.Equal ? matched : $"!{(matched.StartsWith('(') ? matched : "(" + matched + ")")}";
    }

    private static string Literal(ulong value) =>
        value.ToString(CultureInfo.InvariantCulture) + (value <= uint.MaxValue ? "u" : "ull");

    private static void EmitLocales(StringBuilder text, string name, IEnumerable<(string Key, int Index)> entries)
    {
        (string Key, int Index)[] sorted = entries.OrderBy(entry => entry.Key, StringComparer.Ordinal).ToArray();
        text.Append($"inline constexpr LocaleIndex {name}[] = {{\n");
        foreach ((string key, int index) in sorted)
        {
            text.Append($"    {{\"{key}\", {index.ToString(CultureInfo.InvariantCulture)}}},\n");
        }

        text.Append("};\n");
        text.Append($"inline constexpr usize {name}Count = {sorted.Length.ToString(CultureInfo.InvariantCulture)};\n\n");
    }

    // C++ 문자열 리터럴이다. 출력 가능한 ASCII는 그대로, 나머지 byte는 8진 escape(다음 글자를 먹지 않는다)로 쓴다.
    private static string CString(string value)
    {
        var text = new StringBuilder("\"");
        foreach (byte item in Encoding.UTF8.GetBytes(value))
        {
            if (item is >= 0x20 and < 0x7F && item != '"' && item != '\\' && item != '?')
            {
                text.Append((char)item);
            }
            else
            {
                text.Append('\\').Append(Convert.ToString(item, 8).PadLeft(3, '0'));
            }
        }

        return text.Append('"').ToString();
    }
}
