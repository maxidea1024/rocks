using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// CLDR 날짜·시각 표(<see cref="DatesOutputPath"/>)를 만든다(LZ8b): 숫자 profile과 같은 locale마다 그레고리력의 날짜 네 스타일·시각 두 스타일
/// 패턴과, 그 패턴이 쓰는 이름(달·요일·기원·오전 오후·시간대). 이름 목록은 <c>|</c>로 이은 글자 하나다. 패턴 필드가 계약 밖이면 만들지 않는다
/// (<see cref="FormatException"/>). 설계: Docs/Design/Localization/05-Formatting.ko.md 5.7절 "LZ8 구현 규칙".
/// </summary>
public static partial class CldrTables
{
    public const string DatesOutputPath = "Core/Source/Runtime/Localization/Private/CldrDates.generated.h";

    private const string DatesDirectory = "cldr-dates-full/main/";
    private const string DatesFileName = "/ca-gregorian.json";
    private const string DayPeriodInput = "cldr-core/supplemental/dayPeriods.json";
    private const string FullDateStyle = "full";
    private const string CommonEra = "1";
    private const char NameSeparator = '|';
    private const char QuoteMark = '\'';
    private const int MonthCount = 12;
    private const int HourCount = 24;

    private static readonly string[] DateStyles = ["short", "medium", "long", FullDateStyle];
    private static readonly string[] TimeStyles = ["short", "medium"];
    private static readonly string[] WeekdayCodes = ["mon", "tue", "wed", "thu", "fri", "sat", "sun"];
    private static readonly HashSet<string> DateFields = new(["y", "yy", "M", "MM", "MMM", "MMMM", "d", "dd", "G"], StringComparer.Ordinal);
    private static readonly HashSet<string> TimeFields = new(["H", "HH", "h", "hh", "m", "mm", "s", "ss", "a", "B"], StringComparer.Ordinal);
    // 요일 필드와 그 이름 목록 자리다(문맥, 폭).
    private static readonly Dictionary<string, (string Context, string Width)> WeekdayFields = new(StringComparer.Ordinal)
    {
        ["EEE"] = ("format", "abbreviated"),
        ["EEEE"] = ("format", "wide"),
        ["cccc"] = ("stand-alone", "wide"),
    };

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
    /// 날짜(time이 거짓) 또는 시각 패턴의 필드가 5.7절의 것인지 본다. 요일은 full 날짜에만 하나 온다. 어기면 <see cref="FormatException"/>이다.
    /// 돌려주는 값은 요일 필드(없으면 빈 글자)다.
    /// </summary>
    public static string CheckDatePattern(string pattern, bool time, bool full)
    {
        string weekday = "";
        foreach (string field in DatePatternFields(pattern))
        {
            if (!time && full && weekday.Length == 0 && WeekdayFields.ContainsKey(field))
            {
                weekday = field;
                continue;
            }

            if (!(time ? TimeFields : DateFields).Contains(field))
            {
                throw new FormatException($"{LibraryName}: date pattern {pattern} uses field {field}, which is not supported there");
            }
        }

        return weekday;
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

    // 이름이 없는 칸은 빈 글자다(그 locale의 패턴이 쓰지 않는다).
    private sealed record DateProfile(string DateShort, string DateMedium, string DateLong, string DateFull, string TimeShort, string TimeMedium,
        string Months, string ShortMonths, string Weekdays, string Era, string HalfDays, string HourPeriods);

    private static string BuildDates(string root)
    {
        using var sources = new Sources(root);
        Data tags = LoadTagData(sources);
        JsonElement coverage = sources.Load(CoverageInput).GetProperty("coverageLevels");
        JsonElement available = sources.Load(AvailableInput).GetProperty("availableLocales").GetProperty("full");
        JsonElement periods = Supplemental(sources.Load(DayPeriodInput), DayPeriodInput, sources.CldrVersion).GetProperty("dayPeriodRuleSet");

        // 숫자 표와 같은 locale이다(런타임이 같은 사슬로 찾는다).
        SortedSet<string> locales = ModernLocales(coverage, available);
        CheckVendoredMain(sources, locales, DatesDirectory, DatesFileName);
        DateProfile? rootProfile = null;
        var table = new SortedDictionary<string, (string Id, DateProfile Profile)>(StringComparer.Ordinal);
        foreach (string locale in locales)
        {
            JsonElement calendar = sources.Load(DatesDirectory + locale + DatesFileName).GetProperty("main").GetProperty(locale)
                .GetProperty("dates").GetProperty("calendars").GetProperty("gregorian");
            DateProfile profile = BuildDateProfile(locale, calendar, periods);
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

    private static DateProfile BuildDateProfile(string locale, JsonElement calendar, JsonElement periods)
    {
        string Pattern(string kind, string style) => Text(calendar.GetProperty(kind).GetProperty(style));
        string[] dates = DateStyles.Select(style => Pattern("dateFormats", style)).ToArray();
        string[] times = TimeStyles.Select(style => Pattern("timeFormats", style)).ToArray();
        var used = new HashSet<string>(StringComparer.Ordinal);
        string weekday = "";
        for (int index = 0; index < dates.Length; ++index)
        {
            string found = CheckDatePattern(dates[index], time: false, full: DateStyles[index] == FullDateStyle);
            weekday = found.Length != 0 ? found : weekday;
            used.UnionWith(DatePatternFields(dates[index]));
        }

        foreach (string time in times)
        {
            _ = CheckDatePattern(time, time: true, full: false);
            used.UnionWith(DatePatternFields(time));
        }

        string MonthNames(string field, string width) => used.Contains(field)
            ? JoinNames(locale, Enumerable.Range(1, MonthCount).Select(month =>
                Text(calendar.GetProperty("months").GetProperty("format").GetProperty(width).GetProperty(month.ToString(CultureInfo.InvariantCulture)))))
            : "";

        string weekdays = "";
        if (weekday.Length != 0)
        {
            (string context, string width) = WeekdayFields[weekday];
            JsonElement names = calendar.GetProperty("days").GetProperty(context).GetProperty(width);
            weekdays = JoinNames(locale, WeekdayCodes.Select(day => Text(names.GetProperty(day))));
        }

        string era = used.Contains("G") ? JoinNames(locale, [Text(calendar.GetProperty("eras").GetProperty("eraAbbr").GetProperty(CommonEra))]) : "";
        JsonElement dayPeriods = calendar.GetProperty("dayPeriods").GetProperty("format").GetProperty("abbreviated");
        string halves = used.Contains("a") ? JoinNames(locale, [Text(dayPeriods.GetProperty("am")), Text(dayPeriods.GetProperty("pm"))]) : "";
        string hours = used.Contains("B")
            ? JoinNames(locale, DayPeriodHours(locale, periods).Select(period => Text(dayPeriods.GetProperty(period))))
            : "";
        return new DateProfile(dates[0], dates[1], dates[2], dates[3], times[0], times[1], MonthNames("MMMM", "wide"),
            MonthNames("MMM", "abbreviated"), weekdays, era, halves, hours);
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
        EmitSourceHashes(text, sources, DatesDirectory, DatesFileName);
        Line($"// Date profiles {profiles.Count} for {table.Count} keys (Gregorian calendar).");
        Line("#pragma once");
        Line();
        Line("#include \"CldrRules.generated.h\"");
        Line();
        Line("namespace rocks::detail::cldr {");
        Line();
        Line("// clang-format off");
        Line("// Patterns use CLDR fields and ' quotes (UTS #35). Name lists join their items with '|'; a list that no pattern");
        Line("// of the profile uses is empty. Weekdays start on Monday (DayOfWeek), hourPeriods has one name for each hour 0-23.");
        Line("struct DateProfile {");
        Line($"    const char* datePatterns[{DateStyles.Length}]; // {string.Join(", ", DateStyles)}");
        Line($"    const char* timePatterns[{TimeStyles.Length}]; // {string.Join(", ", TimeStyles)}");
        Line("    const char* months;");
        Line("    const char* shortMonths;");
        Line("    const char* weekdays;");
        Line("    const char* era;");
        Line("    const char* halfDays;");
        Line("    const char* hourPeriods;");
        Line("};");
        Line();
        Line("// Index 0 is the root (und) profile.");
        Line("inline constexpr DateProfile DateProfiles[] = {");
        foreach (DateProfile profile in profiles)
        {
            string[] dates = [profile.DateShort, profile.DateMedium, profile.DateLong, profile.DateFull];
            string[] times = [profile.TimeShort, profile.TimeMedium];
            string[] names = [profile.Months, profile.ShortMonths, profile.Weekdays, profile.Era, profile.HalfDays, profile.HourPeriods];
            Line($"    {{{{{string.Join(", ", dates.Select(CString))}}},");
            Line($"     {{{string.Join(", ", times.Select(CString))}}},");
            Line($"     {string.Join(",\n     ", names.Select(CString))}}},");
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

        text.Append($"//   {directory}*{fileName} ({files} files; SHA-256 of the sorted \"name hash\" lines)\n");
        text.Append($"//     {Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(grouped.ToString())))}\n");
    }
}
