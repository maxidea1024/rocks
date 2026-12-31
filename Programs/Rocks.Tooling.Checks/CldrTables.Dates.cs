using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 날짜·시각 표(<see cref="DatesOutputPath"/>)를 만든다(LZ8b·LZ9c·LZ9d): 숫자 profile과 같은 locale마다 그레고리력의 날짜 네 스타일·시각 네
/// 스타일·skeleton 패턴과, 그 패턴이 쓰는 이름(달·요일·기원·오전 오후·하루의 때), GMT 표기. 이름 목록은 <c>|</c>로 이은 글자 하나다. 패턴 필드가
/// 계약 밖이면 만들지 않는다(<see cref="FormatException"/>). 설계: Docs/Design/Localization/05-Formatting.ko.md 5.7절·5.9절.
/// </summary>
public static partial class CldrTables
{
    /// <summary>날짜·시각 스타일 패턴의 종류다. 종류마다 받는 필드가 다르다(<see cref="CheckDatePattern"/>).</summary>
    public enum DatePatternKind
    {
        Date,
        // 요일이 들 수 있는 full 날짜다.
        FullDate,
        Time,
        // 시간대가 꼭 하나 드는 long·full 시각이다.
        ZonedTime,
    }

    public const string DatesOutputPath = "Core/Source/Runtime/Localization/Private/CldrDates.generated.h";

    private const string DatesDirectory = "cldr-dates-full/main/";
    private const string DatesFileName = "/ca-gregorian.json";
    private const string ZonesFileName = "/timeZoneNames.json";
    private const string DayPeriodInput = "cldr-core/supplemental/dayPeriods.json";
    private const string FullStyle = "full";
    private const string CommonEra = "1";
    private const char NameSeparator = '|';
    private const char QuoteMark = '\'';
    private const int MonthCount = 12;
    private const int HourCount = 24;

    private static readonly string[] DateStyles = ["short", "medium", "long", FullStyle];
    private static readonly string[] TimeStyles = ["short", "medium", "long", FullStyle];
    private const int FirstZonedTimeStyle = 2;
    private static readonly string[] WeekdayCodes = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
    private static readonly HashSet<string> DateFields = new(["y", "yy", "M", "MM", "MMM", "MMMM", "d", "dd", "G"], StringComparer.Ordinal);
    private static readonly HashSet<string> WeekdayFields = new(["EEE", "EEEE", "cccc"], StringComparer.Ordinal);
    private static readonly HashSet<string> TimeFields = new(["H", "HH", "h", "hh", "m", "mm", "s", "ss", "a", "B"], StringComparer.Ordinal);
    private static readonly HashSet<string> ZoneFields = new(["z", "zzzz"], StringComparer.Ordinal);

    // 받는 skeleton이다. 런타임 enum TextDateTimeSkeleton과 같은 순서다(CultureDates.cpp가 컴파일 때 맞춰 본다).
    private static readonly string[] Skeletons =
    [
        "y", "yM", "yMd", "yMEd", "yMMM", "yMMMd", "yMMMEd", "yMMMM", "yMMMMd", "yMMMMEd", "Md", "MEd", "MMM", "MMMd", "MMMEd", "MMMM", "MMMMd",
        "MMMMEd", "Ed", "E", "EEEE", "h", "hm", "hms", "H", "Hm", "Hms", "ms",
    ];
    // 원본에 없을 수 있는 skeleton과, 글자 이름을 긴 이름으로 바꿔 그것을 만드는 바탕이다(5.9절).
    private static readonly Dictionary<string, (string Base, char Letter)> DerivedSkeletons = new(StringComparer.Ordinal)
    {
        ["yMMMMd"] = ("yMMMd", 'M'),
        ["yMMMMEd"] = ("yMMMEd", 'M'),
        ["MMMM"] = ("MMM", 'M'),
        ["EEEE"] = ("E", 'E'),
    };
    // skeleton 패턴이 쓸 수 있는 필드다(필드 → 그것이 뜻하는 skeleton 글자).
    private static readonly Dictionary<string, char> SkeletonFields = new(StringComparer.Ordinal)
    {
        ["y"] = 'y',
        ["M"] = 'M',
        ["MM"] = 'M',
        ["MMM"] = 'M',
        ["MMMM"] = 'M',
        ["MMMMM"] = 'M',
        ["L"] = 'M',
        ["LL"] = 'M',
        ["LLL"] = 'M',
        ["LLLL"] = 'M',
        ["LLLLL"] = 'M',
        ["d"] = 'd',
        ["dd"] = 'd',
        ["E"] = 'E',
        ["EEE"] = 'E',
        ["EEEE"] = 'E',
        ["ccc"] = 'E',
        ["cccc"] = 'E',
        ["cccccc"] = 'E',
        ["h"] = 'h',
        ["hh"] = 'h',
        ["K"] = 'h',
        ["H"] = 'H',
        ["HH"] = 'H',
        ["m"] = 'm',
        ["mm"] = 'm',
        ["ss"] = 's',
        ["a"] = 'a',
        ["B"] = 'a',
    };
    // 원본(CLDR 49)이 틀린 skeleton 패턴의 고침이다(5.9절): gd는 주 기준 해(Y — 연말에 해가 틀린다), es-AR·fr-CM은 12시간인데 오전·오후가 없다(부모
    // 언어 es·fr의 패턴을 쓴다). 원본이 적어 둔 값과 달라지면 생성이 실패해 다시 보게 한다.
    private static readonly Dictionary<(string Locale, string Skeleton), (string Source, string Fixed)> SkeletonFixes = new()
    {
        [("gd", "yMMM")] = ("LLL Y", "LLL y"),
        [("es-AR", "hms")] = ("hh:mm:ss", "h:mm:ss\u202Fa"),
        [("fr-CM", "h")] = ("h", "h\u202Fa"),
        [("fr-CM", "hm")] = ("h:mm", "h:mm\u202Fa"),
        [("fr-CM", "hms")] = ("h:mm:ss", "h:mm:ss\u202Fa"),
    };
    // 표의 이름 목록이다: C++ 필드 이름, 그것을 쓰는 패턴 필드, 원본 자리(months·days의 문맥과 폭).
    private static readonly (string Name, string[] Fields, string Kind, string Context, string Width)[] CalendarNames =
    [
        ("months", ["MMMM"], "months", "format", "wide"),
        ("shortMonths", ["MMM"], "months", "format", "abbreviated"),
        ("narrowMonths", ["MMMMM"], "months", "format", "narrow"),
        ("aloneMonths", ["LLLL"], "months", "stand-alone", "wide"),
        ("shortAloneMonths", ["LLL"], "months", "stand-alone", "abbreviated"),
        ("narrowAloneMonths", ["LLLLL"], "months", "stand-alone", "narrow"),
        ("weekdays", ["EEEE"], "days", "format", "wide"),
        ("shortWeekdays", ["E", "EEE"], "days", "format", "abbreviated"),
        ("aloneWeekdays", ["cccc"], "days", "stand-alone", "wide"),
        ("shortAloneWeekdays", ["ccc"], "days", "stand-alone", "abbreviated"),
        ("shortestAloneWeekdays", ["cccccc"], "days", "stand-alone", "short"),
    ];
    private static readonly string[] OtherNames = ["era", "halfDays", "hourPeriods"];

    /// <summary>원본에서 생성한 날짜·시각 헤더 텍스트다. 원본이 계약과 다르면(<see cref="FormatException"/>) 표를 만들지 않는다.</summary>
    public static string GenerateDates(string root) => Guarded(() => BuildDates(root));

    /// <summary>
    /// CLDR 날짜 패턴의 필드(같은 글자가 이어진 것)를 순서대로 돌려준다. <c>'</c> 인용 안의 글자는 필드가 아니다.
    /// 예: <c>d 'de' MMMM</c>는 d, MMMM이다. 닫지 않은 인용은 <see cref="FormatException"/>이다.
    /// </summary>
    public static IReadOnlyList<string> DatePatternFields(string pattern)
    {
        var fields = new List<string>();
        bool quoted = false;
        for (int index = 0; index < pattern.Length;)
        {
            char value = pattern[index];
            if (value == QuoteMark)
            {
                // ''는 인용 안팎에서 따옴표 글자다.
                if (index + 1 < pattern.Length && pattern[index + 1] == QuoteMark)
                {
                    index += 2;
                    continue;
                }

                quoted = !quoted;
                ++index;
                continue;
            }

            if (quoted || !char.IsAsciiLetter(value))
            {
                ++index;
                continue;
            }

            int end = index;
            while (end < pattern.Length && pattern[end] == value)
            {
                ++end;
            }

            fields.Add(pattern[index..end]);
            index = end;
        }

        return quoted ? throw new FormatException($"{LibraryName}: date pattern {pattern} has an open quote") : fields;
    }

    /// <summary>
    /// 스타일 패턴의 필드가 5.7절·5.9절의 것인지 본다. 요일은 <see cref="DatePatternKind.FullDate"/>에만 많아야 하나, 시간대는
    /// <see cref="DatePatternKind.ZonedTime"/>에 꼭 하나 온다. 어기면 <see cref="FormatException"/>이다.
    /// </summary>
    public static void CheckDatePattern(string pattern, DatePatternKind kind)
    {
        HashSet<string> allowed = kind is DatePatternKind.Time or DatePatternKind.ZonedTime ? TimeFields : DateFields;
        HashSet<string>? single = kind switch
        {
            DatePatternKind.FullDate => WeekdayFields,
            DatePatternKind.ZonedTime => ZoneFields,
            _ => null,
        };
        bool found = false;
        foreach (string field in DatePatternFields(pattern))
        {
            if (!found && single is not null && single.Contains(field))
            {
                found = true;
                continue;
            }

            if (!allowed.Contains(field))
            {
                throw new FormatException($"{LibraryName}: date pattern {pattern} uses field {field}, which is not supported there");
            }
        }

        if (kind == DatePatternKind.ZonedTime && !found)
        {
            throw new FormatException($"{LibraryName}: time pattern {pattern} has no time zone field");
        }
    }

    /// <summary>
    /// skeleton의 패턴이 그 칸을 꼭 한 번씩 담는지 본다(<c>yMMMd</c>는 해·달·날). 12시간(<c>h</c>)에는 오전·오후나 하루의 때가 하나 더 든다. 예:
    /// <c>yMMMd</c>에 <c>d MMM y</c>. 모르는 필드, 빠지거나 남는 칸은 <see cref="FormatException"/>이다.
    /// </summary>
    public static void CheckSkeletonPattern(string skeleton, string pattern)
    {
        var letters = new List<char>();
        foreach (string field in DatePatternFields(pattern))
        {
            letters.Add(SkeletonFields.TryGetValue(field, out char letter)
                ? letter
                : throw new FormatException($"{LibraryName}: pattern {pattern} of {skeleton} uses field {field}, which is not supported there"));
        }

        IEnumerable<char> expected = skeleton.Distinct();
        if (skeleton.Contains('h', StringComparison.Ordinal))
        {
            expected = expected.Append('a');
        }

        if (!letters.Order().SequenceEqual(expected.Order()))
        {
            throw new FormatException($"{LibraryName}: pattern {pattern} does not show the fields of {skeleton} once each");
        }
    }

    /// <summary>
    /// 패턴에서 letter(달 <c>M</c>, 요일 <c>E</c>)의 글자 이름을 긴 이름으로 바꾼다: <c>MMM</c> → <c>MMMM</c>, <c>LLL</c> → <c>LLLL</c>,
    /// <c>E</c> → <c>EEEE</c>, <c>ccc</c> → <c>cccc</c>. 숫자 칸(<c>M</c>)과 인용은 그대로다. 예: <c>d. MMM y</c> → <c>d. MMMM y</c>.
    /// </summary>
    public static string WidenPatternNames(string pattern, char letter)
    {
        var wide = new StringBuilder();
        bool quoted = false;
        for (int index = 0; index < pattern.Length;)
        {
            char value = pattern[index];
            quoted ^= value == QuoteMark;
            int end = index + 1;
            if (quoted || !char.IsAsciiLetter(value))
            {
                wide.Append(value);
                index = end;
                continue;
            }

            while (end < pattern.Length && pattern[end] == value)
            {
                ++end;
            }

            string field = pattern[index..end];
            wide.Append((letter, field) switch
            {
                ('M', "MMM") => "MMMM",
                ('M', "LLL") => "LLLL",
                ('E', "E" or "EEE") => "EEEE",
                ('E', "ccc" or "cccccc") => "cccc",
                _ => field,
            });
            index = end;
        }

        return wide.ToString();
    }

    /// <summary>
    /// 지역화한 GMT 표기의 조각이다(UTS #35 <c>O</c>·<c>OOOO</c>): <c>GMT{0}</c>의 앞뒤, 차이가 0일 때의 글자, <c>hourFormat</c>의 부호·구분자·끝 글자.
    /// </summary>
    public sealed record ZoneFormat(string Before, string After, string Zero, string Positive, string Negative, string Separator, string PositiveEnd,
        string NegativeEnd);

    /// <summary>
    /// <c>gmtFormat</c>과 <c>hourFormat</c>(<c>+HH:mm;-HH:mm</c>)을 조각으로 나눈다. 시의 자리 수는 버린다(짧은 꼴은 한 자리, 긴 꼴은 두 자리다). <c>{0}</c>이
    /// 하나가 아니거나, 양수·음수 두 꼴이 아니거나, 두 꼴의 구분자가 다르면 <see cref="FormatException"/>이다.
    /// </summary>
    public static ZoneFormat ParseZoneFormat(string gmtFormat, string hourFormat)
    {
        string[] around = gmtFormat.Split("{0}");
        string[] signs = hourFormat.Split(';');
        if (around.Length != 2 || gmtFormat.Contains(QuoteMark, StringComparison.Ordinal) || signs.Length != 2)
        {
            throw new FormatException($"{LibraryName}: time zone format {gmtFormat} with {hourFormat} is not supported");
        }

        (string sign, string separator, string end) = ParseHourFormat(signs[0], hourFormat);
        (string negativeSign, string negativeSeparator, string negativeEnd) = ParseHourFormat(signs[1], hourFormat);
        string zero = (around[0] + around[1]).Trim();
        return separator == negativeSeparator && sign != negativeSign && zero.Length != 0
            ? new ZoneFormat(around[0], around[1], zero, sign, negativeSign, separator, end, negativeEnd)
            : throw new FormatException($"{LibraryName}: time zone format {gmtFormat} with {hourFormat} is not supported");
    }

    private static (string Sign, string Separator, string End) ParseHourFormat(string half, string hourFormat)
    {
        int hour = half.IndexOf('H', StringComparison.Ordinal);
        int afterHour = half.LastIndexOf('H') + 1;
        int minute = half.IndexOf("mm", StringComparison.Ordinal);
        bool supported = hour > 0 && afterHour - hour <= 2 && minute >= afterHour &&
                         DatePatternFields(half).Count == 2 && !half.Contains(QuoteMark, StringComparison.Ordinal);
        return supported
            ? (half[..hour], half[afterHour..minute], half[(minute + 2)..])
            : throw new FormatException($"{LibraryName}: hour format {hourFormat} is not supported");
    }

    /// <summary>
    /// 하루를 나누는 이름 규칙(<c>_from</c>·<c>_before</c>, 정각 규칙 <c>_at</c>은 건너뜀)을 시(0–23)마다의 이름 24칸으로 편다. 자정을 넘는 구간도 받는다.
    /// 시가 비거나 겹치거나, 정시가 아니면 <see cref="FormatException"/>이다.
    /// </summary>
    public static string[] ExpandDayPeriods(IEnumerable<(string Period, string From, string Before)> rules, string source)
    {
        var hours = new string[HourCount];
        foreach ((string period, string from, string before) in rules)
        {
            int first = PeriodHour(from, source);
            int last = PeriodHour(before, source);
            int count = last > first ? last - first : last + HourCount - first;
            for (int offset = 0; offset < count; ++offset)
            {
                int hour = (first + offset) % HourCount;
                if (hours[hour] is not null)
                {
                    throw new FormatException($"{LibraryName}: day periods of {source} overlap at hour {hour}");
                }

                hours[hour] = period;
            }
        }

        int missing = Array.IndexOf(hours, null);
        return missing < 0 ? hours : throw new FormatException($"{LibraryName}: day periods of {source} leave hour {missing} without a name");
    }

    private static int PeriodHour(string value, string source)
    {
        string[] parts = value.Split(':');
        return parts.Length == 2 && parts[1] == "00" && int.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out int hour) &&
               hour <= HourCount
            ? hour
            : throw new FormatException($"{LibraryName}: day period time {value} of {source} is not a whole hour");
    }

    // 패턴과 이름 목록이다. 순서는 표의 필드 순서이고, 그 locale의 패턴이 쓰지 않는 이름은 빈 글자다.
    private sealed record DateProfile(string[] Patterns, string[] Names, ZoneFormat Zone)
    {
        // 배열은 값으로 비교한다(같은 내용의 profile을 하나로 모은다).
        public bool Equals(DateProfile? other) =>
            other is not null && Patterns.SequenceEqual(other.Patterns) && Names.SequenceEqual(other.Names) && Zone == other.Zone;

        public override int GetHashCode()
        {
            var hash = new HashCode();
            foreach (string value in Patterns.Concat(Names))
            {
                hash.Add(value, StringComparer.Ordinal);
            }

            hash.Add(Zone);
            return hash.ToHashCode();
        }
    }

    private static string BuildDates(string root)
    {
        using var sources = new Sources(root);
        Data tags = LoadTagData(sources);
        JsonElement coverage = sources.Load(CoverageInput).GetProperty("coverageLevels");
        JsonElement available = sources.Load(AvailableInput).GetProperty("availableLocales").GetProperty("full");
        JsonElement periods = Supplemental(sources.Load(DayPeriodInput), DayPeriodInput, sources.CldrVersion).GetProperty("dayPeriodRuleSet");

        // 숫자 표와 같은 locale이다(런타임이 같은 사슬로 찾는다).
        SortedSet<string> locales = ModernLocales(coverage, available);
        CheckVendoredMain(sources, locales, DatesDirectory, DatesFileName, ZonesFileName);
        DateProfile? rootProfile = null;
        var table = new SortedDictionary<string, (string Id, DateProfile Profile)>(StringComparer.Ordinal);
        foreach (string locale in locales)
        {
            JsonElement calendar = sources.Load(DatesDirectory + locale + DatesFileName).GetProperty("main").GetProperty(locale)
                .GetProperty("dates").GetProperty("calendars").GetProperty("gregorian");
            JsonElement zones = sources.Load(DatesDirectory + locale + ZonesFileName).GetProperty("main").GetProperty(locale)
                .GetProperty("dates").GetProperty("timeZoneNames");
            DateProfile profile = BuildDateProfile(locale, calendar, zones, periods);
            if (locale == RootLanguage)
            {
                rootProfile = profile;
                continue;
            }

            string key = MatchKey(tags, locale) ?? throw new FormatException($"{LibraryName}: date locale {locale} has no likely subtags");
            AddKeyed(table, key, (locale, profile), "date locale");
        }

        return EmitDates(sources, table, rootProfile ?? throw new FormatException($"{LibraryName}: the root (und) dates are missing"));
    }

    private static DateProfile BuildDateProfile(string locale, JsonElement calendar, JsonElement zones, JsonElement periods)
    {
        var patterns = new List<string>();
        foreach (string style in DateStyles)
        {
            string pattern = Text(calendar.GetProperty("dateFormats").GetProperty(style));
            CheckDatePattern(pattern, style == FullStyle ? DatePatternKind.FullDate : DatePatternKind.Date);
            patterns.Add(pattern);
        }

        for (int index = 0; index < TimeStyles.Length; ++index)
        {
            string pattern = Text(calendar.GetProperty("timeFormats").GetProperty(TimeStyles[index]));
            CheckDatePattern(pattern, index < FirstZonedTimeStyle ? DatePatternKind.Time : DatePatternKind.ZonedTime);
            patterns.Add(pattern);
        }

        JsonElement available = calendar.GetProperty("dateTimeFormats").GetProperty("availableFormats");
        patterns.AddRange(Skeletons.Select(skeleton => SkeletonPattern(locale, available, skeleton)));

        HashSet<string> used = patterns.SelectMany(DatePatternFields).ToHashSet(StringComparer.Ordinal);
        var names = new List<string>();
        foreach ((string _, string[] fields, string kind, string context, string width) in CalendarNames)
        {
            if (!fields.Any(used.Contains))
            {
                names.Add("");
                continue;
            }

            JsonElement source = calendar.GetProperty(kind).GetProperty(context).GetProperty(width);
            IEnumerable<string> keys = kind == "days"
                ? WeekdayCodes
                : Enumerable.Range(1, MonthCount).Select(month => month.ToString(CultureInfo.InvariantCulture));
            names.Add(JoinNames(locale, keys.Select(key => Text(source.GetProperty(key)))));
        }

        JsonElement dayPeriods = calendar.GetProperty("dayPeriods").GetProperty("format").GetProperty("abbreviated");
        names.Add(used.Contains("G") ? JoinNames(locale, [Text(calendar.GetProperty("eras").GetProperty("eraAbbr").GetProperty(CommonEra))]) : "");
        names.Add(used.Contains("a") ? JoinNames(locale, [Text(dayPeriods.GetProperty("am")), Text(dayPeriods.GetProperty("pm"))]) : "");
        names.Add(used.Contains("B")
            ? JoinNames(locale, DayPeriodHours(locale, periods).Select(period => Text(dayPeriods.GetProperty(period))))
            : "");
        return new DateProfile(patterns.ToArray(), names.ToArray(),
            ParseZoneFormat(Text(zones.GetProperty("gmtFormat")), Text(zones.GetProperty("hourFormat"))));
    }

    private static string SkeletonPattern(string locale, JsonElement available, string skeleton)
    {
        string pattern;
        if (available.TryGetProperty(skeleton, out JsonElement own))
        {
            pattern = Text(own);
        }
        else if (DerivedSkeletons.TryGetValue(skeleton, out (string Base, char Letter) derived))
        {
            pattern = WidenPatternNames(Text(available.GetProperty(derived.Base)), derived.Letter);
        }
        else
        {
            throw new FormatException($"{LibraryName}: {locale} has no pattern for {skeleton}");
        }

        if (SkeletonFixes.TryGetValue((locale, skeleton), out (string Source, string Fixed) known))
        {
            pattern = pattern == known.Source
                ? known.Fixed
                : throw new FormatException($"{LibraryName}: {locale} {skeleton} is now {pattern}; review its entry in SkeletonFixes");
        }

        CheckSkeletonPattern(skeleton, pattern);
        return pattern;
    }

    // locale의 시간대 규칙이다. subtag를 떼며 찾는다(ICU DayPeriodRules — zh-Hant는 zh 규칙).
    private static string[] DayPeriodHours(string locale, JsonElement periods)
    {
        for (string step = locale; ; step = step[..step.LastIndexOf('-')])
        {
            if (periods.TryGetProperty(step, out JsonElement rules))
            {
                return ExpandDayPeriods(
                    rules.EnumerateObject().Where(rule => !rule.Value.TryGetProperty("_at", out _))
                        .Select(rule => (rule.Name, Text(rule.Value.GetProperty("_from")), Text(rule.Value.GetProperty("_before")))),
                    step);
            }

            if (!step.Contains('-', StringComparison.Ordinal))
            {
                throw new FormatException($"{LibraryName}: {locale} uses day periods but has no day period rules");
            }
        }
    }

    private static string JoinNames(string locale, IEnumerable<string> names)
    {
        string[] items = names.ToArray();
        return items.All(name => name.Length != 0 && !name.Contains(NameSeparator, StringComparison.Ordinal))
            ? string.Join(NameSeparator, items)
            : throw new FormatException($"{LibraryName}: {locale} has a date name that is empty or contains {NameSeparator}");
    }

    private static string EmitDates(Sources sources, SortedDictionary<string, (string Id, DateProfile Profile)> table, DateProfile rootProfile)
    {
        var profiles = new List<DateProfile> { rootProfile };
        var indices = new Dictionary<DateProfile, int> { [rootProfile] = 0 };
        foreach ((string _, DateProfile profile) in table.Values)
        {
            if (indices.TryAdd(profile, profiles.Count))
            {
                profiles.Add(profile);
            }
        }

        var text = new StringBuilder();
        void Line(string value = "") => text.Append(value).Append('\n');
        Line("// Generated file. Do not edit by hand: Rocks.ToolTests cldr-tables --root . --write");
        Line($"// CLDR {sources.CldrVersion}, generator version {GeneratorVersion}. Source SHA-256:");
        EmitSourceHashes(text, sources, DatesDirectory, "/{ca-gregorian,timeZoneNames}.json");
        // 언어끼리 많이 겹치는 글자는 한 번씩만 두고 번호로 가리킨다. 번호 0은 빈 글자다.
        var patternPool = new DateTextPool();
        var namePool = new DateTextPool();
        var zones = profiles.Select(profile => profile.Zone).Distinct().ToList();
        var rows = new List<string>();
        foreach (DateProfile profile in profiles)
        {
            string Numbers(IEnumerable<string> values, DateTextPool pool) => "{" + string.Join(", ", values.Select(pool.Add)) + "}";
            int styles = DateStyles.Length + TimeStyles.Length;
            rows.Add($"    {{{Numbers(profile.Patterns.Take(DateStyles.Length), patternPool)}, " +
                     $"{Numbers(profile.Patterns.Skip(DateStyles.Length).Take(TimeStyles.Length), patternPool)}, " +
                     $"{Numbers(profile.Patterns.Skip(styles), patternPool)}, " +
                     $"{string.Join(", ", profile.Names.Select(namePool.Add))}, {zones.IndexOf(profile.Zone)}}},");
        }

        AppendComment(text, "// ", $"Date profiles {profiles.Count} for {table.Count} keys (Gregorian calendar), {patternPool.Texts.Count} patterns, " +
             $"{namePool.Texts.Count} name lists, {zones.Count} time zone formats.");
        Line("#pragma once");
        Line();
        Line("#include \"CldrRules.generated.h\"");
        Line();
        Line("namespace rocks::detail::cldr {");
        Line();
        Line("// clang-format off");
        Line("// Patterns use CLDR fields and ' quotes (UTS #35).");
        EmitTexts(text, "DatePatterns", patternPool.Texts);
        Line("// Name lists join their items with '|'. Weekdays start on Monday (DayOfWeek), hour periods have one name for each");
        Line("// hour 0-23.");
        EmitTexts(text, "DateNames", namePool.Texts);
        Line("// Localized GMT format (UTS #35 O and OOOO). zero replaces the whole text when the offset is zero.");
        Line("struct ZoneFormat {");
        foreach (string name in new[] { "before", "after", "zero", "positive", "negative", "separator", "positiveEnd", "negativeEnd" })
        {
            Line($"    const char* {name};");
        }

        Line("};");
        Line();
        Line("inline constexpr ZoneFormat ZoneFormats[] = {");
        foreach (ZoneFormat zone in zones)
        {
            string[] parts = [zone.Before, zone.After, zone.Zero, zone.Positive, zone.Negative, zone.Separator, zone.PositiveEnd, zone.NegativeEnd];
            Line($"    {{{string.Join(", ", parts.Select(CString))}}},");
        }

        Line("};");
        Line();
        Line("// In the order of TextDateTimeSkeleton.");
        EmitTexts(text, "DateTimeSkeletonNames", Skeletons);
        Line("// Indices of DatePatterns, DateNames and ZoneFormats. A list that no pattern of the profile uses is 0 (empty).");
        Line("struct DateProfile {");
        Line($"    uint16 datePatterns[{DateStyles.Length}]; // {string.Join(", ", DateStyles)}");
        Line($"    uint16 timePatterns[{TimeStyles.Length}]; // {string.Join(", ", TimeStyles)}");
        Line($"    uint16 skeletons[{Skeletons.Length}];");
        foreach (string name in CalendarNames.Select(names => names.Name).Concat(OtherNames))
        {
            Line($"    uint16 {name};");
        }

        Line("    uint16 zone;");
        Line("};");
        Line();
        Line("// Index 0 is the root (und) profile.");
        Line("inline constexpr DateProfile DateProfiles[] = {");
        foreach (string row in rows)
        {
            Line(row);
        }

        Line("};");
        Line($"inline constexpr usize DateProfilesCount = {profiles.Count.ToString(CultureInfo.InvariantCulture)};");
        Line();
        EmitLocales(text, "DateLocales", table.Select(pair => (pair.Key, indices[pair.Value.Profile])));
        Line("// clang-format on");
        Line();
        Line("} // namespace rocks::detail::cldr");
        return text.ToString();
    }

    // 겹치지 않는 글자 목록이다. 넣은 순서가 번호이고 0은 빈 글자다.
    private sealed class DateTextPool
    {
        private readonly Dictionary<string, int> indices = new(StringComparer.Ordinal) { [""] = 0 };

        public List<string> Texts { get; } = [""];

        public int Add(string value)
        {
            if (!indices.TryGetValue(value, out int index))
            {
                index = Texts.Count;
                indices.Add(value, index);
                Texts.Add(value);
            }

            return index <= ushort.MaxValue ? index : throw new FormatException($"{LibraryName}: too many date texts");
        }
    }

    private static void EmitTexts(StringBuilder text, string name, IEnumerable<string> values)
    {
        text.Append($"inline constexpr const char* {name}[] = {{\n");
        foreach (string value in values)
        {
            text.Append($"    {CString(value)},\n");
        }

        text.Append("};\n\n");
    }

    // 원본 해시 주석이다. directory 아래의 locale 파일은 한 줄로 묶는다.
    private static void EmitSourceHashes(StringBuilder text, Sources sources, string directory, string fileName)
    {
        var grouped = new StringBuilder();
        int files = 0;
        foreach ((string name, string hash) in sources.Hashes)
        {
            if (name.StartsWith(directory, StringComparison.Ordinal))
            {
                grouped.Append(name).Append(' ').Append(hash).Append('\n');
                ++files;
                continue;
            }

            text.Append($"//   {name}\n//     {hash}\n");
        }

        AppendComment(text, "//   ", $"{directory}*{fileName} ({files} files; SHA-256 of the sorted \"name hash\" lines)");
        text.Append($"//     {Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(grouped.ToString())))}\n");
    }

    // 주석 글을 낱말 사이에서 나누어 서식 검사의 줄 길이(100자) 안에 적는다. prefix는 줄마다 붙는다("//"로 시작한다).
    private static void AppendComment(StringBuilder text, string prefix, string comment)
    {
        const int MaxColumns = 100;
        string line = prefix;
        bool empty = true;
        foreach (string word in comment.Split(' '))
        {
            if (!empty && line.Length + 1 + word.Length > MaxColumns)
            {
                text.Append(line).Append('\n');
                line = prefix;
                empty = true;
            }

            line += empty ? word : " " + word;
            empty = false;
        }

        text.Append(line).Append('\n');
    }
}
