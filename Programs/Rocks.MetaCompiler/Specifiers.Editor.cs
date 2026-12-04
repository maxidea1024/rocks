using System.Globalization;
using System.Text;

namespace Rocks.MetaCompiler;

// 필드 편집 메타데이터 지정자다(Docs/Design/EditorMetadata 2장 — CU1b). 값 모양·문자열 규칙은 여기서, 필드 형식에 따른 규칙(숫자 종류·
// 범위 순서·단위 대상·컨테이너·DisplayAfter)은 SchemaValidator.Editor.cs가 본다. 플래그 지정자는 값을 받지 않는다(값을 주면 지정자 문법이
// RMC2000으로 거부한다 — EditorMetadata 4.1절). 숫자 한정자 값은 정규 숫자 토큰 텍스트로 둔다(필드 형식이 정해진 뒤 해석한다).
internal sealed record FieldEditorSpec
{
    public static readonly FieldEditorSpec None = new();

    // "" · "Edit" · "DisplayOnly"(RMC3401 — 둘 다는 오류).
    public string Exposure { get; init; } = "";

    // "" · "Archetype" · "Instance"(RMC3401 — 노출 없이 쓰면 오류).
    public string Scope { get; init; } = "";

    public string Help { get; init; } = "";

    // 값 없는 표시·편집 플래그 이름(FieldEditFlags와 같은 이름)이다. 정렬한 목록이다.
    public IReadOnlyList<string> Flags { get; init; } = [];

    // 숫자 한정자의 정규 숫자 토큰(없으면 "")이다.
    public string Min { get; init; } = "";

    public string Max { get; init; } = "";

    public string SliderMin { get; init; } = "";

    public string SliderMax { get; init; } = "";

    public string Step { get; init; } = "";

    public string SliderExponent { get; init; } = "";

    // DisplayUnit 열거자 이름(없으면 "")이다.
    public string Units { get; init; } = "";

    public string ElementTitle { get; init; } = "";

    // 같은 타입(기반 포함) 필드의 도구 이름이다.
    public string DisplayAfter { get; init; } = "";

    // 객체·클래스 필터(EditorMetadata 2.6절)의 리플렉션 타입 C++ 정규 이름 목록이다(선언 순서).
    public IReadOnlyList<string> AllowedTypes { get; init; } = [];

    public IReadOnlyList<string> ExcludedTypes { get; init; } = [];

    // ROCKS_INTERFACE C++ 정규 이름이다.
    public string MustImplement { get; init; } = "";

    // 후보 함수(EditorMetadata 2.5절)다: "Function"(같은 클래스·기반의 멤버) 또는 "Type::Function"(그 타입의 static).
    public string Options { get; init; } = "";

    // 편집 조건 원문(EditorMetadata 3장 — 없으면 "")이다. 형식 검사·후위 표 생성은 SchemaValidator·EditConditionCompiler가 한다.
    public string EnableIf { get; init; } = "";

    public string ShowIf { get; init; } = "";

    public bool HasFlag(string name) => Flags.Contains(name);

    public bool IsEmpty => Exposure.Length == 0 && Scope.Length == 0 && Help.Length == 0 && Flags.Count == 0 && Min.Length == 0 &&
        Max.Length == 0 && SliderMin.Length == 0 && SliderMax.Length == 0 && Step.Length == 0 && SliderExponent.Length == 0 &&
        Units.Length == 0 && ElementTitle.Length == 0 && DisplayAfter.Length == 0 && AllowedTypes.Count == 0 && ExcludedTypes.Count == 0 &&
        MustImplement.Length == 0 && Options.Length == 0 && EnableIf.Length == 0 && ShowIf.Length == 0;

    public bool Equals(FieldEditorSpec? other) =>
        other is not null && Exposure == other.Exposure && Scope == other.Scope && Help == other.Help && Flags.SequenceEqual(other.Flags) &&
        Min == other.Min && Max == other.Max && SliderMin == other.SliderMin && SliderMax == other.SliderMax && Step == other.Step &&
        SliderExponent == other.SliderExponent && Units == other.Units && ElementTitle == other.ElementTitle && DisplayAfter == other.DisplayAfter &&
        AllowedTypes.SequenceEqual(other.AllowedTypes) && ExcludedTypes.SequenceEqual(other.ExcludedTypes) && MustImplement == other.MustImplement &&
        Options == other.Options && EnableIf == other.EnableIf && ShowIf == other.ShowIf;

    public override int GetHashCode() => HashCode.Combine(Exposure, Scope, Help, Flags.Count, Min, Max, Units, DisplayAfter);
}

internal static class EditorSpecifiers
{
    // 런타임 FieldEditFlags 순서의 플래그 지정자다(Meta/EditorMetadata.h — 비트 = 목록 위치). Edit·DisplayOnly는 노출이고 비트가 아니다.
    public static readonly string[] FlagBits =
        ["Advanced", "InlineToggle", "NoInlineToggle", "MultiLine", "FixedUnits", "NoClear", "AllowAbstract", "FixedSize", "FixedOrder",
         "NoDuplicate", "FlattenStruct", "NoAlpha", "NoReset", "RebuildOnChange", "ExclusiveMin", "ExclusiveMax"];

    // 받는 플래그다.
    private static readonly string[] AcceptedFlags =
        ["Advanced", "InlineToggle", "NoInlineToggle", "MultiLine", "FixedUnits", "NoClear", "AllowAbstract", "FixedSize", "FixedOrder", "NoDuplicate", "FlattenStruct", "NoAlpha",
         "NoReset", "RebuildOnChange", "ExclusiveMin", "ExclusiveMax"];

    private static readonly string[] TextKeys =
        ["EditScope", "Help", "Units", "ElementTitle", "DisplayAfter", "AllowedTypes", "ExcludedTypes", "MustImplement", "Options", "EnableIf",
         "ShowIf"];

    // 타입 필터 목록 하나의 상한이다(런타임 MaxEditTypeFilters와 같다).
    public const int MaxEditTypeFilters = 64;

    public static readonly string[] NumberKeys = ["Min", "Max", "SliderMin", "SliderMax", "Step", "SliderExponent"];

    // 표시 문자열 한도다(런타임 Meta/EditorMetadata.h와 같은 값 — EditorMetadata 1.2절).
    public const int MaxDisplayNameBytes = 128;
    public const int MaxHelpBytes = 1024;
    public const int MaxCategoryDepth = 8;
    public const int MaxCategorySegmentBytes = 64;
    public const int MaxCategoryBytes = 256;
    public const int MaxElementTitleBytes = 256;

    // 편집 조건 원문·표 길이 상한이다(런타임 MaxEditConditionBytes·MaxEditConditionOps와 같다 — EditorMetadata 3.3절).
    public const int MaxEditConditionBytes = 256;
    public const int MaxEditConditionOps = 64;

    // 런타임 DisplayUnit 열거자 이름이다(Core/Math/DisplayUnit.h — None 제외, 같은 순서. 값 = 위치 + 1).
    public static readonly string[] UnitNames =
        ["Micrometers", "Millimeters", "Centimeters", "Meters", "Kilometers", "Inches", "Feet", "Yards", "Miles", "Lightyears", "Degrees", "Radians",
         "CentimetersPerSecond", "MetersPerSecond", "KilometersPerHour", "MilesPerHour", "DegreesPerSecond", "RadiansPerSecond",
         "CentimetersPerSecondSquared", "MetersPerSecondSquared", "Celsius", "Fahrenheit", "Kelvin", "Micrograms", "Milligrams", "Grams",
         "Kilograms", "MetricTons", "Ounces", "Pounds", "Stones", "GramsPerCubicCentimeter", "GramsPerCubicMeter", "KilogramsPerCubicCentimeter",
         "KilogramsPerCubicMeter", "Newtons", "PoundsForce", "KilogramsForce", "KilogramCentimetersPerSecondSquared", "NewtonMeters",
         "KilogramCentimetersSquaredPerSecondSquared", "NewtonSeconds", "KilogramCentimeters", "KilogramMeters", "Decibels", "Hertz", "Kilohertz",
         "Megahertz", "Gigahertz", "RevolutionsPerMinute", "Bytes", "Kilobytes", "Megabytes", "Gigabytes", "Terabytes", "Lumens", "Candela", "Lux",
         "CandelaPerMeter2", "Nit", "ExposureValue", "Nanoseconds", "Microseconds", "Milliseconds", "Seconds", "Minutes", "Hours", "Days", "Months",
         "Years", "PixelsPerInch", "Percentage", "Multiplier", "Pascals", "KiloPascals", "MegaPascals", "GigaPascals"];

    public static bool IsFieldKey(string key) =>
        key is "Edit" or "DisplayOnly" || AcceptedFlags.Contains(key) || TextKeys.Contains(key) || NumberKeys.Contains(key);

    public static bool IsFlagKey(string key) => key is "Edit" or "DisplayOnly" || AcceptedFlags.Contains(key);

    public static bool IsTextKey(string key) => TextKeys.Contains(key);

    // values(지정자 전체)에서 편집 지정자를 읽는다. 값 모양은 호출자(Specifiers.Property)가 이미 봤다.
    public static FieldEditorSpec ParseField(IReadOnlyDictionary<string, string?> texts, IReadOnlyDictionary<string, string?> numbers,
        IReadOnlySet<string> flags, string symbol)
    {
        bool edit = flags.Contains("Edit");
        bool display = flags.Contains("DisplayOnly");
        string scope = texts.GetValueOrDefault("EditScope") ?? "";
        if (edit && display)
        {
            throw new MetadataException($"{symbol}: Edit and DisplayOnly cannot be used together", "RMC3401",
                "Use Edit for an editable Inspector row or DisplayOnly for a read-only row (Docs/Design/EditorMetadata section 2.1).");
        }

        if (texts.ContainsKey("EditScope") && !edit && !display)
        {
            throw new MetadataException($"{symbol}: EditScope needs Edit or DisplayOnly", "RMC3401",
                "Add Edit or DisplayOnly, or remove EditScope (Docs/Design/EditorMetadata section 2.1).");
        }

        if (texts.ContainsKey("EditScope") && scope is not ("Archetype" or "Instance"))
        {
            throw new MetadataException($"{symbol}: EditScope must be \"Archetype\" or \"Instance\"", "RMC3401",
                "Use EditScope = \"Archetype\" (prefab and class defaults) or \"Instance\" (placed instances).");
        }

        string help = texts.GetValueOrDefault("Help") ?? "";
        if (texts.ContainsKey("Help") && (help.Length == 0 || !IsDisplayText(help, MaxHelpBytes, allowNewline: true)))
        {
            throw new MetadataException($"{symbol}: Help must be non-empty UTF-8 text without control characters (except new line) and at most {MaxHelpBytes} bytes", "RMC3404",
                "Write a short English help text; the first line is the short description (Docs/Design/EditorMetadata section 1.2).");
        }

        string units = texts.GetValueOrDefault("Units") ?? "";
        if (texts.ContainsKey("Units") && !UnitNames.Contains(units))
        {
            throw new MetadataException($"{symbol}: unknown Units \"{units}\"", "RMC3409",
                "Use a DisplayUnit name such as \"Centimeters\", \"Degrees\" or \"Seconds\" (Core/Math/DisplayUnit.h); abbreviations are not accepted.");
        }

        if (flags.Contains("FixedUnits") && units.Length == 0)
        {
            throw new MetadataException($"{symbol}: FixedUnits needs Units", "RMC3409", "Add Units = \"…\" or remove FixedUnits.");
        }

        string title = texts.GetValueOrDefault("ElementTitle") ?? "";
        if (texts.ContainsKey("ElementTitle") && (title.Length == 0 || !IsDisplayText(title, MaxElementTitleBytes, allowNewline: false)))
        {
            throw new MetadataException($"{symbol}: ElementTitle must be non-empty UTF-8 text without control characters and at most {MaxElementTitleBytes} bytes", "RMC3404");
        }

        string after = texts.GetValueOrDefault("DisplayAfter") ?? "";
        if (texts.ContainsKey("DisplayAfter") && !Specifiers.IsAsciiIdentifier(after))
        {
            throw new MetadataException($"{symbol}: DisplayAfter must name a field", "RMC3417");
        }

        IReadOnlyList<string> TypeList(string key)
        {
            if (!texts.TryGetValue(key, out string? list) || list is null)
            {
                return [];
            }

            string[] names = list.Split(',');
            if (names.Length > MaxEditTypeFilters || names.Any(name => !IsQualifiedName(name)) ||
                names.Distinct(StringComparer.Ordinal).Count() != names.Length)
            {
                throw new MetadataException($"{symbol}: {key} must list distinct reflected type names separated by ',' without spaces", "RMC3415",
                    "Write the C++ qualified names, for example AllowedTypes = \"rocks::StaticMesh,rocks::SkeletalMesh\" (Docs/Design/EditorMetadata section 2.6).");
            }

            return names;
        }

        IReadOnlyList<string> allowed = TypeList("AllowedTypes");
        IReadOnlyList<string> excluded = TypeList("ExcludedTypes");
        string mustImplement = texts.GetValueOrDefault("MustImplement") ?? "";
        if (texts.ContainsKey("MustImplement") && !IsQualifiedName(mustImplement))
        {
            throw new MetadataException($"{symbol}: MustImplement must name a reflected interface", "RMC3415");
        }

        string options = texts.GetValueOrDefault("Options") ?? "";
        if (texts.ContainsKey("Options") && !IsQualifiedName(options))
        {
            throw new MetadataException($"{symbol}: Options must name a function (Function or Type::Function)", "RMC3414");
        }

        foreach (string key in new[] { "EnableIf", "ShowIf" })
        {
            if (texts.TryGetValue(key, out string? condition) &&
                (string.IsNullOrWhiteSpace(condition) || !IsDisplayText(condition, MaxEditConditionBytes, allowNewline: false)))
            {
                throw new MetadataException($"{symbol}: {key} must be a non-empty expression without control characters and at most {MaxEditConditionBytes} bytes", "RMC3410",
                    "Docs/Design/EditorMetadata section 3.2.");
            }
        }

        foreach (string key in NumberKeys)
        {
            if (numbers.TryGetValue(key, out string? literal) && literal is not null && !IsNumberToken(literal))
            {
                throw new MetadataException($"{symbol}: {key} must be a decimal number", "RMC3406");
            }
        }

        if (flags.Contains("ExclusiveMin") && !numbers.ContainsKey("Min") || flags.Contains("ExclusiveMax") && !numbers.ContainsKey("Max"))
        {
            throw new MetadataException($"{symbol}: ExclusiveMin and ExclusiveMax need Min and Max", "RMC3407");
        }

        return new()
        {
            Exposure = edit ? "Edit" : display ? "DisplayOnly" : "",
            Scope = scope,
            Help = help,
            Flags = [.. FlagBits.Where(flags.Contains)],
            Min = numbers.GetValueOrDefault("Min") ?? "",
            Max = numbers.GetValueOrDefault("Max") ?? "",
            SliderMin = numbers.GetValueOrDefault("SliderMin") ?? "",
            SliderMax = numbers.GetValueOrDefault("SliderMax") ?? "",
            Step = numbers.GetValueOrDefault("Step") ?? "",
            SliderExponent = numbers.GetValueOrDefault("SliderExponent") ?? "",
            Units = units,
            ElementTitle = title,
            DisplayAfter = after,
            AllowedTypes = allowed,
            ExcludedTypes = excluded,
            MustImplement = mustImplement,
            Options = options,
            EnableIf = texts.GetValueOrDefault("EnableIf") ?? "",
            ShowIf = texts.GetValueOrDefault("ShowIf") ?? "",
        };
    }

    // C++ 이름(식별자를 "::"로 이은 것 — 앞 "::" 없음)인지다.
    public static bool IsQualifiedName(string text) =>
        text.Length != 0 && text.Split("::").All(Specifiers.IsAsciiIdentifier);

    // 지정자 숫자 토큰 -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?인지다(EditorMetadata 2.3절).
    public static bool IsNumberToken(string text)
    {
        int position = 0;
        if (position < text.Length && text[position] == '-')
        {
            ++position;
        }

        int digits = position;
        while (position < text.Length && char.IsAsciiDigit(text[position]))
        {
            ++position;
        }

        if (position == digits || (text[digits] == '0' && position - digits > 1))
        {
            return false;
        }

        if (position < text.Length && text[position] == '.')
        {
            int fraction = ++position;
            while (position < text.Length && char.IsAsciiDigit(text[position]))
            {
                ++position;
            }

            if (position == fraction)
            {
                return false;
            }
        }

        if (position < text.Length && text[position] is 'e' or 'E')
        {
            ++position;
            if (position < text.Length && text[position] is '+' or '-')
            {
                ++position;
            }

            int exponent = position;
            while (position < text.Length && char.IsAsciiDigit(text[position]))
            {
                ++position;
            }

            if (position == exponent)
            {
                return false;
            }
        }

        return position == text.Length;
    }

    // 정수 토큰(소수점·지수 없음)인지다.
    public static bool IsIntegerToken(string text) => IsNumberToken(text) && !text.Contains('.') && !text.Contains('e') && !text.Contains('E');

    public static double ParseReal(string token) => double.Parse(token, NumberStyles.Float, CultureInfo.InvariantCulture);

    // 표시 문자열 규칙(EditorMetadata 1.2절): 제어 문자(allowNewline이면 '\n' 제외)·DEL 없음, UTF-8 byte 수 maxBytes 이하.
    public static bool IsDisplayText(string text, int maxBytes, bool allowNewline) =>
        IsWellFormedUtf16(text) && Encoding.UTF8.GetByteCount(text) <= maxBytes &&
        text.All(c => !char.IsControl(c) || (allowNewline && c == '\n'));

    private static bool IsWellFormedUtf16(string text)
    {
        for (int index = 0; index < text.Length; ++index)
        {
            if (char.IsHighSurrogate(text[index]))
            {
                if (index + 1 >= text.Length || !char.IsLowSurrogate(text[index + 1]))
                {
                    return false;
                }

                ++index;
            }
            else if (char.IsLowSurrogate(text[index]))
            {
                return false;
            }
        }

        return true;
    }

    // 범주 경로 문법(UiToolkit 7.3 (d), EditorMetadata 1.2절): '|' 마디마다 비어 있지 않고 앞뒤 공백 없음, 마디·깊이·전체 한도.
    public static bool IsCategoryPath(string path)
    {
        if (path.Length == 0)
        {
            return true;
        }

        if (!IsDisplayText(path, MaxCategoryBytes, allowNewline: false))
        {
            return false;
        }

        string[] segments = path.Split('|');
        return segments.Length <= MaxCategoryDepth && segments.All(segment => segment.Length != 0 &&
            Encoding.UTF8.GetByteCount(segment) <= MaxCategorySegmentBytes && segment[0] != ' ' && segment[^1] != ' ');
    }
}
