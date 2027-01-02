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

    // 필드별 enum 거름(EditorMetadata 2.11절)의 열거자 도구 이름 목록이다(지정자에 쓴 순서, ToolPrefix 없음). 둘 중 하나만 쓴다(RMC3419).
    public IReadOnlyList<string> AllowedValues { get; init; } = [];

    public IReadOnlyList<string> ExcludedValues { get; init; } = [];

    public bool HasFlag(string name) => Flags.Contains(name);

    public bool IsEmpty => Exposure.Length == 0 && Scope.Length == 0 && Help.Length == 0 && Flags.Count == 0 && Min.Length == 0 &&
        Max.Length == 0 && SliderMin.Length == 0 && SliderMax.Length == 0 && Step.Length == 0 && SliderExponent.Length == 0 &&
        Units.Length == 0 && ElementTitle.Length == 0 && DisplayAfter.Length == 0 && AllowedTypes.Count == 0 && ExcludedTypes.Count == 0 &&
        MustImplement.Length == 0 && Options.Length == 0 && EnableIf.Length == 0 && ShowIf.Length == 0 && AllowedValues.Count == 0 &&
        ExcludedValues.Count == 0;

    public bool Equals(FieldEditorSpec? other) =>
        other is not null && Exposure == other.Exposure && Scope == other.Scope && Help == other.Help && Flags.SequenceEqual(other.Flags) &&
        Min == other.Min && Max == other.Max && SliderMin == other.SliderMin && SliderMax == other.SliderMax && Step == other.Step &&
        SliderExponent == other.SliderExponent && Units == other.Units && ElementTitle == other.ElementTitle && DisplayAfter == other.DisplayAfter &&
        AllowedTypes.SequenceEqual(other.AllowedTypes) && ExcludedTypes.SequenceEqual(other.ExcludedTypes) && MustImplement == other.MustImplement &&
        Options == other.Options && EnableIf == other.EnableIf && ShowIf == other.ShowIf && AllowedValues.SequenceEqual(other.AllowedValues) &&
        ExcludedValues.SequenceEqual(other.ExcludedValues);

    public override int GetHashCode() => HashCode.Combine(Exposure, Scope, Help, Flags.Count, Min, Max, Units, DisplayAfter);
}

// 타입 편집 메타데이터 지정자다(Docs/Design/EditorMetadata 2.9절 — CU1d). 표시 문자열은 CLASS·STRUCT·ENUM, 범주 목록과 선택 목록
// 플래그는 CLASS만이다. ClassModel.Editor는 선언이 쓴 값이고 EffectiveEditor는 부모와 병합한 값(UHT 규칙)이다.
internal sealed record TypeEditorSpec
{
    public static readonly TypeEditorSpec None = new();

    public string DisplayName { get; init; } = "";

    public string Category { get; init; } = "";

    public string Help { get; init; } = "";

    public IReadOnlyList<string> HideCategories { get; init; } = [];

    public IReadOnlyList<string> ShowCategories { get; init; } = [];

    public IReadOnlyList<string> AutoExpandCategories { get; init; } = [];

    public IReadOnlyList<string> AutoCollapseCategories { get; init; } = [];

    public IReadOnlyList<string> PrioritizeCategories { get; init; } = [];

    public bool HiddenInPicker { get; init; }

    public bool NotPlaceable { get; init; }

    public bool CollapseCategories { get; init; }

    // 하위 클래스 필드 숨김·여러 줄(EditorMetadata 2.12절)이다. 세 목록은 선언이 쓴 필드 도구 이름(병합하지 않는다)이고, HiddenFields·
    // MultiLineFields는 SchemaValidator가 부모와 병합해 EffectiveEditor에만 채우는 필드 안정 ID(Guid 문자열 — descriptor와 같은 철자)다.
    public IReadOnlyList<string> HideFields { get; init; } = [];

    public IReadOnlyList<string> ShowFields { get; init; } = [];

    public IReadOnlyList<string> MultiLineFields { get; init; } = [];

    public IReadOnlyList<string> HiddenFieldIds { get; init; } = [];

    public IReadOnlyList<string> MultiLineFieldIds { get; init; } = [];

    public bool IsEmpty => DisplayName.Length == 0 && Category.Length == 0 && Help.Length == 0 && HideCategories.Count == 0 &&
        ShowCategories.Count == 0 && AutoExpandCategories.Count == 0 && AutoCollapseCategories.Count == 0 && PrioritizeCategories.Count == 0 &&
        !HiddenInPicker && !NotPlaceable && !CollapseCategories && HideFields.Count == 0 && ShowFields.Count == 0 && MultiLineFields.Count == 0 &&
        HiddenFieldIds.Count == 0 && MultiLineFieldIds.Count == 0;

    public bool Equals(TypeEditorSpec? other) =>
        other is not null && DisplayName == other.DisplayName && Category == other.Category && Help == other.Help &&
        HideCategories.SequenceEqual(other.HideCategories) && ShowCategories.SequenceEqual(other.ShowCategories) &&
        AutoExpandCategories.SequenceEqual(other.AutoExpandCategories) && AutoCollapseCategories.SequenceEqual(other.AutoCollapseCategories) &&
        PrioritizeCategories.SequenceEqual(other.PrioritizeCategories) && HiddenInPicker == other.HiddenInPicker && NotPlaceable == other.NotPlaceable &&
        CollapseCategories == other.CollapseCategories &&
        HideFields.SequenceEqual(other.HideFields) && ShowFields.SequenceEqual(other.ShowFields) && MultiLineFields.SequenceEqual(other.MultiLineFields) &&
        HiddenFieldIds.SequenceEqual(other.HiddenFieldIds) && MultiLineFieldIds.SequenceEqual(other.MultiLineFieldIds);

    public override int GetHashCode() => HashCode.Combine(DisplayName, Category, Help, HideCategories.Count, ShowCategories.Count, HiddenInPicker, NotPlaceable);

    // 부모(병합된 값 — 뿌리 클래스는 None)와 병합한 값이다(UE UhtClass.cs MergeCategories·MergeShowCategories·PrioritizeCategories —
    // EditorMetadata 2.9절). 지울 때 남은 항목 순서는 유지하고 합친 목록은 중복 없이 처음 나온 순서다(UE는 이전 UHT 호환으로 중복을 남긴다 —
    // Rocks는 보임 하나가 숨김을 푼다). 표시 문자열과 HiddenInPicker·CollapseCategories는 상속하지 않고 NotPlaceable은 상속한다. 숨김에도 없고 상위 경로도 숨겨지지
    // 않아 아무것도 다시 보이지 않는 보임 항목은 dropped에 담는다(UE는 조용히 버린다 — Rocks는 오류다).
    public TypeEditorSpec MergeWith(TypeEditorSpec parent) => MergeWith(parent, out _);

    public TypeEditorSpec MergeWith(TypeEditorSpec parent, out IReadOnlyList<string> dropped)
    {
        List<string> unused = [];
        List<string> hide = [.. HideCategories];
        AddUnique(hide, parent.HideCategories);
        List<string> show = [.. parent.ShowCategories];
        foreach (string value in ShowCategories)
        {
            if (hide.Remove(value))
            {
                continue;
            }

            string[] segments = value.Split('|');
            bool kept = false;
            for (int count = 1; count < segments.Length && !kept; ++count)
            {
                if (hide.Contains(string.Join('|', segments.Take(count))))
                {
                    AddUnique(show, [value]);
                    kept = true;
                }
            }

            if (!kept)
            {
                unused.Add(value);
            }
        }

        dropped = unused;

        List<string> expand = [.. AutoExpandCategories];
        List<string> collapse = [.. AutoCollapseCategories];
        List<string> parentExpand = [.. parent.AutoExpandCategories];
        List<string> parentCollapse = [.. parent.AutoCollapseCategories];
        foreach (string value in AutoExpandCategories)
        {
            collapse.Remove(value);
            parentCollapse.Remove(value);
        }

        foreach (string value in AutoCollapseCategories)
        {
            expand.Remove(value);
            parentExpand.Remove(value);
        }

        AddUnique(collapse, parentCollapse);
        AddUnique(expand, parentExpand);
        return this with
        {
            HideCategories = hide,
            ShowCategories = show,
            AutoExpandCategories = expand,
            AutoCollapseCategories = collapse,
            PrioritizeCategories = PrioritizeCategories.Count != 0 ? PrioritizeCategories : parent.PrioritizeCategories,
            NotPlaceable = NotPlaceable || parent.NotPlaceable,
        };
    }

    private static void AddUnique(List<string> list, IEnumerable<string> values)
    {
        foreach (string value in values)
        {
            if (!list.Contains(value))
            {
                list.Add(value);
            }
        }
    }
}

internal static class EditorSpecifiers
{
    // CLASS 범주 목록 지정자다(EditorMetadata 2.9절 — 값은 ';'로 이은 범주 경로).
    public static readonly string[] TypeListKeys =
        ["HideCategories", "ShowCategories", "AutoExpandCategories", "AutoCollapseCategories", "PrioritizeCategories"];

    // CLASS 필드 숨김·여러 줄 지정자다(EditorMetadata 2.12절 — 값은 ';'로 이은 필드 도구 이름).
    public static readonly string[] FieldListKeys = ["HideFields", "ShowFields", "MultiLineFields"];

    // 타입 범주 목록 전체 byte 상한이다(런타임 MaxCategoryListBytes와 같다).
    public const int MaxCategoryListBytes = 1024;

    // 필드 숨김·여러 줄 목록 하나의 상한이다(런타임 MaxTypeFieldOverrides와 같다 — 병합 뒤 목록에도 적용).
    public const int MaxTypeFieldOverrides = 64;

    // 타입 지정자의 표시 문자열(DisplayName·Category·Help — RMC3404·RMC3405)과 범주 목록(RMC3418)을 읽는다. classes가 아니면 목록·플래그는 없다
    // (호출자가 지정자 표에서 거른다).
    public static TypeEditorSpec ParseType(IReadOnlyDictionary<string, string?> texts, IReadOnlySet<string> flags, string symbol)
    {
        string displayName = texts.GetValueOrDefault("DisplayName") ?? "";
        if (texts.ContainsKey("DisplayName") && (displayName.Length == 0 || !IsDisplayText(displayName, MaxDisplayNameBytes, allowNewline: false)))
        {
            throw new MetadataException($"{symbol}: DisplayName must be non-empty UTF-8 text without control characters and at most {MaxDisplayNameBytes} bytes", "RMC3404");
        }

        string help = texts.GetValueOrDefault("Help") ?? "";
        if (texts.ContainsKey("Help") && (help.Length == 0 || !IsDisplayText(help, MaxHelpBytes, allowNewline: true)))
        {
            throw new MetadataException($"{symbol}: Help must be non-empty UTF-8 text without control characters (except new line) and at most {MaxHelpBytes} bytes", "RMC3404");
        }

        string category = texts.GetValueOrDefault("Category") ?? "";
        if (texts.ContainsKey("Category") && (category.Length == 0 || !IsCategoryPath(category)))
        {
            throw new MetadataException($"{symbol}: Category must be a category path (segments separated by '|', no empty segment, no leading or trailing space)", "RMC3405");
        }

        IReadOnlyList<string> List(string key) => texts.TryGetValue(key, out string? text) && text is not null ? ParseCategoryList(text, key, symbol) : [];
        IReadOnlyList<string> FieldList(string key)
        {
            if (!texts.TryGetValue(key, out string? text) || text is null)
            {
                return [];
            }

            string[] names = text.Split(';');
            if (names.Length > MaxTypeFieldOverrides || names.Any(name => !Specifiers.IsAsciiIdentifier(name)) ||
                names.Distinct(StringComparer.Ordinal).Count() != names.Length)
            {
                throw new MetadataException($"{symbol}: {key} must list at most {MaxTypeFieldOverrides} distinct field tool names separated by ';' without spaces", "RMC3420",
                    "Write field tool names such as HideFields = \"errorText;hintText\" (Docs/Design/EditorMetadata section 2.12).");
            }

            return names;
        }

        TypeEditorSpec spec = new()
        {
            DisplayName = displayName,
            Category = category,
            Help = help,
            HideCategories = List("HideCategories"),
            ShowCategories = List("ShowCategories"),
            AutoExpandCategories = List("AutoExpandCategories"),
            AutoCollapseCategories = List("AutoCollapseCategories"),
            PrioritizeCategories = List("PrioritizeCategories"),
            HiddenInPicker = flags.Contains("HiddenInPicker"),
            NotPlaceable = flags.Contains("NotPlaceable"),
            CollapseCategories = flags.Contains("CollapseCategories"),
            HideFields = FieldList("HideFields"),
            ShowFields = FieldList("ShowFields"),
            MultiLineFields = FieldList("MultiLineFields"),
        };
        if (spec.HideFields.FirstOrDefault(spec.ShowFields.Contains) is string hiddenAndShown)
        {
            throw new MetadataException($"{symbol}: field {hiddenAndShown} is in both HideFields and ShowFields", "RMC3420",
                "List the field in one of them (Docs/Design/EditorMetadata section 2.12).");
        }
        // 한 선언의 반대 목록에 같은 범주를 두면 뜻이 모호하다(UE는 나중 지정자가 이긴다 — Rocks는 거부한다).
        foreach ((IReadOnlyList<string> left, IReadOnlyList<string> right, string pair) in new[]
        {
            (spec.HideCategories, spec.ShowCategories, "HideCategories and ShowCategories"),
            (spec.AutoExpandCategories, spec.AutoCollapseCategories, "AutoExpandCategories and AutoCollapseCategories"),
        })
        {
            if (left.FirstOrDefault(right.Contains) is string both)
            {
                throw new MetadataException($"{symbol}: category {both} is in both {pair}", "RMC3418");
            }
        }

        return spec;
    }

    // ';'로 이은 범주 경로 목록이다(빈 항목·중복·범주 문법·전체 byte 한도 — RMC3418).
    public static IReadOnlyList<string> ParseCategoryList(string text, string key, string symbol)
    {
        string[] items = text.Split(';');
        if (Encoding.UTF8.GetByteCount(text) > MaxCategoryListBytes || items.Any(item => item.Length == 0 || !IsCategoryPath(item)) ||
            items.Distinct(StringComparer.Ordinal).Count() != items.Length)
        {
            throw new MetadataException($"{symbol}: {key} must list distinct category paths separated by ';' (at most {MaxCategoryListBytes} bytes)", "RMC3418",
                "Write category paths such as \"Rendering|Lighting;Physics\" (Docs/Design/EditorMetadata section 2.9).");
        }

        return items;
    }

    // 런타임 FieldEditFlags 순서의 플래그 지정자다(Meta/EditorMetadata.h — 비트 = 목록 위치). Edit·DisplayOnly는 노출이고 비트가 아니다.
    public static readonly string[] FlagBits =
        ["Advanced", "InlineToggle", "NoInlineToggle", "MultiLine", "FixedUnits", "NoClear", "AllowAbstract", "FixedSize", "FixedOrder",
         "NoDuplicate", "FlattenStruct", "NoAlpha", "NoReset", "RebuildOnChange", "ExclusiveMin", "ExclusiveMax", "Instanced"];

    // 받는 플래그다.
    private static readonly string[] AcceptedFlags =
        ["Advanced", "InlineToggle", "NoInlineToggle", "MultiLine", "FixedUnits", "NoClear", "AllowAbstract", "FixedSize", "FixedOrder", "NoDuplicate", "FlattenStruct", "NoAlpha",
         "NoReset", "RebuildOnChange", "ExclusiveMin", "ExclusiveMax", "Instanced"];

    private static readonly string[] TextKeys =
        ["EditScope", "Help", "Units", "ElementTitle", "DisplayAfter", "AllowedTypes", "ExcludedTypes", "MustImplement", "Options", "EnableIf",
         "ShowIf", "AllowedValues", "ExcludedValues"];

    // 타입 필터 목록 하나의 상한이다(런타임 MaxEditTypeFilters와 같다).
    public const int MaxEditTypeFilters = 64;

    // enum 거름 목록 하나의 상한이다(런타임 MaxEditEnumFilters와 같다 — EditorMetadata 2.11절).
    public const int MaxEditEnumFilters = 64;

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
        IReadOnlyList<string> ValueList(string key)
        {
            if (!texts.TryGetValue(key, out string? list) || list is null)
            {
                return [];
            }

            string[] names = list.Split(',');
            if (names.Length > MaxEditEnumFilters || names.Any(name => !Specifiers.IsEnumToolName(name)) ||
                names.Distinct(StringComparer.Ordinal).Count() != names.Length)
            {
                throw new MetadataException($"{symbol}: {key} must list at most {MaxEditEnumFilters} distinct enumerator tool names separated by ',' without spaces", "RMC3419",
                    "Write enumerator tool names without the enum ToolPrefix, for example AllowedValues = \"Auto,Always\" (Docs/Design/EditorMetadata section 2.11).");
            }

            return names;
        }

        IReadOnlyList<string> allowedValues = ValueList("AllowedValues");
        IReadOnlyList<string> excludedValues = ValueList("ExcludedValues");
        if (allowedValues.Count != 0 && excludedValues.Count != 0)
        {
            throw new MetadataException($"{symbol}: AllowedValues and ExcludedValues cannot be used together", "RMC3419",
                "Keep only AllowedValues listing the offered enumerators (Docs/Design/EditorMetadata section 2.11).");
        }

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
            AllowedValues = allowedValues,
            ExcludedValues = excludedValues,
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

        // ';'는 범주 목록 구분자라 경로에 쓸 수 없다(EditorMetadata 2.9절).
        if (path.Contains(';'))
        {
            return false;
        }

        string[] segments = path.Split('|');
        return segments.Length <= MaxCategoryDepth && segments.All(segment => segment.Length != 0 &&
            Encoding.UTF8.GetByteCount(segment) <= MaxCategorySegmentBytes && segment[0] != ' ' && segment[^1] != ' ');
    }
}
