using System.Globalization;
using System.Text.Json;

namespace Rocks.Tooling.Checks;

/// <summary>
/// UE 실행 기준값 장면의 속성 표다(Docs/Design/UiToolkit/47-UeParityDump.ko.md 47.3.1절). 마디 종류마다 <c>props</c> 키, 부모 종류마다
/// <c>slot</c> 키를 정하고, 장면 원본 읽기·정규화 JSON 쓰기·C++ 초기화 식 쓰기를 한곳에서 한다. 표의 필드 순서는 C++
/// <c>UeParityTypes.h</c>의 구조체 멤버 순서와 같아야 한다(지정 초기화는 선언 순서만 받는다).
/// </summary>
internal static class UeUiParitySchema
{
    /// <summary>필드 값의 종류다.</summary>
    public enum FieldKind
    {
        /// <summary>유한한 수. AllowNegative가 거짓이면 0 이상이다.</summary>
        Number,

        /// <summary>0 이상의 수 또는 지정 없음(null). C++에서는 NoSize다.</summary>
        OptionalNumber,

        /// <summary>정수 또는 지정 없음(null). C++에서는 has 플래그와 값 두 멤버다.</summary>
        OptionalInt,

        Bool,

        /// <summary>Choices 가운데 하나다. C++에서는 CppEnum 열거자다.</summary>
        Choice,

        /// <summary>[x, y].</summary>
        Pair,

        /// <summary>[왼쪽, 위, 오른쪽, 아래].</summary>
        Margin,

        /// <summary>Probe 사건 이름 목록. C++에서는 EventBit 합이다.</summary>
        Events,

        /// <summary>정수. AllowNegative가 거짓이면 Minimum(기본 0) 이상이다.</summary>
        Int,

        /// <summary>
        /// [[칸 번호, 비중], …]. 번호는 0 이상 MaxGridTracks 미만이고 겹치지 않는다. C++에서는 칸마다의 비중 배열(길이
        /// MaxGridTracks)이고 빠진 칸은 0이다(UE에서 비중 0은 지정 없음과 같다 — 47.3.1절).
        /// </summary>
        FillList,

        /// <summary>
        /// {방향: {rule, target}}. 방향은 NavigationDirections, 규칙은 NavigationRules다(47.3.5절). C++에서는 방향마다의 규칙 배열
        /// navigationRule과 대상 마디 id 배열 navigationTarget이다. 대상이 장면 마디인지는 장면을 다 읽은 뒤 호출자가 본다.
        /// </summary>
        Navigation,
    }

    /// <summary>방향 하나의 경계 규칙이다. Target은 대상 마디 id이고 없으면 빈 문자열이다.</summary>
    public sealed record NavigationEntry(string Direction, string Rule, string Target);

    /// <summary>
    /// 속성 하나다. Default는 장면에서 뺐을 때의 UE 기본값이다(47.3.1절). DefaultFrom이 있으면 빠졌을 때 그 필드(표에서 앞에 있어야
    /// 한다)의 값을 쓴다.
    /// </summary>
    public sealed record Field(
        string Key,
        FieldKind Kind,
        object? Default = null,
        string[]? Choices = null,
        string? CppEnum = null,
        string? CppName = null,
        bool Required = false,
        bool AllowNegative = false,
        string? DefaultFrom = null,
        int Minimum = 0)
    {
        public string Member => CppName ?? Key;
    }

    /// <summary>마디 종류의 props 표다. Group은 C++ NodeDesc의 멤버 이름이다(속성이 없으면 null).</summary>
    public sealed record PropsSchema(string? Group, Field[] Fields);

    public static readonly string[] ProbeEvents = ["PointerDown", "PointerUp", "PointerMove", "KeyDown", "KeyUp"];
    public static readonly string[] Visibilities = ["Visible", "Collapsed", "Hidden", "HitTestInvisible", "SelfHitTestInvisible"];
    public static readonly string[] Aligns = ["Fill", "Start", "Center", "End"];
    public static readonly string[] Flows = ["Inherit", "LeftToRight", "RightToLeft"];
    public static readonly string[] SlotRules = ["Auto", "Fill", "FillContent"];

    // UE EStretch 이름이다. ScaleBySafeZone은 받지 않는다(47.3.1절 — 화면 없는 실행의 안전 영역 배율은 늘 1).
    public static readonly string[] Stretches =
        ["None", "Fill", "ScaleToFit", "ScaleToFitX", "ScaleToFitY", "ScaleToFill", "UserSpecified", "UserSpecifiedWithClipping"];

    public static readonly string[] StretchDirections = ["Both", "DownOnly", "UpOnly"];

    // UE EUINavigation 앞 여섯·Rocks FocusDirection 순서다.
    public static readonly string[] NavigationDirections = ["Left", "Right", "Up", "Down", "Next", "Previous"];

    // UE EUINavigationRule·Rocks NavigationRule 순서다. 뒤 셋은 대상 마디가 있어야 한다(47.3.5절).
    public static readonly string[] NavigationRules = ["Escape", "Stop", "Wrap", "Explicit", "Custom", "CustomBoundary"];

    private static readonly string[] TargetedNavigationRules = ["Explicit", "Custom", "CustomBoundary"];

    /// <summary>Grid 채움 비중을 줄 수 있는 칸 수다(C++ MaxGridTracks와 같다).</summary>
    public const int MaxGridTracks = 8;

    /// <summary>자식을 하나까지만 받는 마디다.</summary>
    public static readonly string[] SingleChildTypes = ["Probe", "Box", "Fit", "Scale"];

    /// <summary>자식이 정확히 둘인 메뉴 마디다: 첫째는 내용, 둘째는 메뉴 내용(47.3.4절).</summary>
    public const string MenuType = "Menu";

    private static readonly Field[] AlignFields =
    [
        new("padding", FieldKind.Margin, new double[] { 0, 0, 0, 0 }),
        new("hAlign", FieldKind.Choice, "Fill", Aligns, "ParityAlign"),
        new("vAlign", FieldKind.Choice, "Fill", Aligns, "ParityAlign"),
    ];

    // SWrapBox 기본값이다(SWrapBox.h). 줄 정렬 기본은 HAlign_Left(143행)다.
    private static readonly Field[] WrapProps =
    [
        new("preferredSize", FieldKind.Number, 100.0),
        new("innerPadding", FieldKind.Pair, new double[] { 0, 0 }),
        new("useAllottedSize", FieldKind.Bool, false),
        new("hAlign", FieldKind.Choice, "Start", Aligns, "ParityAlign", CppName: "lineAlign"),
    ];

    /// <summary>마디 종류별 props다. 키 순서가 NodeTypes 순서다.</summary>
    public static readonly Dictionary<string, PropsSchema> Props = new()
    {
        ["Probe"] = new("probe",
        [
            new("size", FieldKind.Pair, new double[] { 0, 0 }),
            new("focusable", FieldKind.Bool, false),
            new("handles", FieldKind.Events, new List<string>()),
            new("previewHandles", FieldKind.Events, new List<string>()),
            new("captures", FieldKind.Events, new List<string>()),
            new("releases", FieldKind.Events, new List<string>()),
            // 거짓이면 처리하지 않는 KeyDown을 navigation으로 바꾸지 않는다(47.3.5절).
            new("keyNavigation", FieldKind.Bool, true),
            new("navigation", FieldKind.Navigation, new List<NavigationEntry>()),
        ]),
        ["Box"] = new("box",
        [
            new("width", FieldKind.OptionalNumber),
            new("height", FieldKind.OptionalNumber),
            new("minWidth", FieldKind.OptionalNumber),
            new("minHeight", FieldKind.OptionalNumber),
            new("maxWidth", FieldKind.OptionalNumber),
            new("maxHeight", FieldKind.OptionalNumber),
            new("minAspect", FieldKind.OptionalNumber),
            new("maxAspect", FieldKind.OptionalNumber),
            .. AlignFields,
        ]),
        ["VStack"] = new("stack", [new("flow", FieldKind.Choice, "Inherit", Flows, "ParityFlow")]),
        ["HStack"] = new("stack", [new("flow", FieldKind.Choice, "Inherit", Flows, "ParityFlow")]),
        ["Overlay"] = new(null, []),
        ["Canvas"] = new(null, []),
        ["Grid"] = new("grid",
        [
            new("columnFill", FieldKind.FillList, new List<double[]>()),
            new("rowFill", FieldKind.FillList, new List<double[]>()),
        ]),
        ["Wrap"] = new("wrap", WrapProps),
        ["VWrap"] = new("wrap", WrapProps),
        ["Fit"] = new("fit",
        [
            new("stretch", FieldKind.Choice, "None", Stretches, "ParityStretch"),
            new("direction", FieldKind.Choice, "Both", StretchDirections, "ParityStretchDirection"),
            new("userScale", FieldKind.Number, 1.0),
            // SScaleBox HAlign·VAlign 기본은 가운데다(SScaleBox.h 83–84행).
            new("hAlign", FieldKind.Choice, "Center", Aligns, "ParityAlign"),
            new("vAlign", FieldKind.Choice, "Center", Aligns, "ParityAlign"),
            new("ignoreInheritedScale", FieldKind.Bool, false),
        ]),
        ["Scale"] = new("scale", [new("scale", FieldKind.Number, 1.0)]),
        // UE SMenuAnchor 같은 창 메뉴 ↔ Rocks MenuAnchor다(47.3.4절). 배치·방식은 마디 표에 고정한다.
        ["Menu"] = new(null, []),
    };

    private static readonly Field[] StackSlot =
    [
        new("rule", FieldKind.Choice, null, SlotRules, "SlotRule", Required: true),
        new("weight", FieldKind.Number, 1.0),
        // UE FillContent 축소 비율은 지정하지 않으면 weight와 같다(BasicLayoutWidgetSlot.h 499–510행).
        new("shrink", FieldKind.Number, DefaultFrom: "weight"),
        new("min", FieldKind.Number, 0.0, CppName: "minSize"),
        new("max", FieldKind.Number, 0.0, CppName: "maxSize"),
        .. AlignFields,
    ];

    // Overlay slot의 zOrder는 C++ SlotDesc에서 정렬 필드 뒤에 있다.
    private static readonly Field[] OverlaySlot = [.. AlignFields, new("zOrder", FieldKind.OptionalInt, AllowNegative: true)];

    // UE SConstraintCanvas slot 기본값이다(SConstraintCanvas.h). zOrder는 UE에서 float이라 Overlay zOrder와 다른 멤버다.
    private static readonly Field[] CanvasSlot =
    [
        new("anchors", FieldKind.Margin, new double[] { 0, 0, 0, 0 }, AllowNegative: true),
        new("offset", FieldKind.Margin, new double[] { 0, 0, 1, 1 }, AllowNegative: true),
        new("alignment", FieldKind.Pair, new double[] { 0.5, 0.5 }, AllowNegative: true),
        new("autoSize", FieldKind.Bool, false),
        new("zOrder", FieldKind.Number, 0.0, CppName: "canvasZOrder", AllowNegative: true),
    ];

    private static readonly Field[] GridSlot =
    [
        new("column", FieldKind.Int, 0),
        new("row", FieldKind.Int, 0),
        new("columnSpan", FieldKind.Int, 1, Minimum: 1),
        new("rowSpan", FieldKind.Int, 1, Minimum: 1),
        new("layer", FieldKind.Int, 0, AllowNegative: true),
        new("nudge", FieldKind.Pair, new double[] { 0, 0 }, AllowNegative: true),
        .. AlignFields,
    ];

    private static readonly Field[] WrapSlot =
    [
        new("forceNewLine", FieldKind.Bool, false),
        new("fillEmptySpace", FieldKind.Bool, false),
        new("fillLineWhenSizeLessThan", FieldKind.OptionalNumber),
        .. AlignFields,
    ];

    /// <summary>부모 종류별 slot 표다. 표에 없는 부모 아래에는 slot을 둘 수 없다.</summary>
    public static readonly Dictionary<string, Field[]> Slots = new()
    {
        ["VStack"] = StackSlot,
        ["HStack"] = StackSlot,
        ["Overlay"] = OverlaySlot,
        ["Canvas"] = CanvasSlot,
        ["Grid"] = GridSlot,
        ["Wrap"] = WrapSlot,
        ["VWrap"] = WrapSlot,
    };

    public static string[] NodeTypes => [.. Props.Keys];

    /// <summary>
    /// owner의 필드를 표대로 읽는다. 표에 없는 키는 호출자가 먼저 거른다. 빠진 필드는 Default(필수면 실패)다.
    /// </summary>
    public static SortedDictionary<string, object?> ReadFields(JsonElement owner, Field[] fields, string where, Func<string, Exception> fail)
    {
        var values = new SortedDictionary<string, object?>(StringComparer.Ordinal);
        foreach (Field field in fields)
        {
            if (owner.ValueKind != JsonValueKind.Object || !owner.TryGetProperty(field.Key, out JsonElement value))
            {
                if (field.Required)
                {
                    throw fail($"{where}: missing '{field.Key}'");
                }

                values[field.Key] = field.DefaultFrom is null ? field.Default : values[field.DefaultFrom];
                continue;
            }

            values[field.Key] = ReadValue(field, value, $"{where} '{field.Key}'", fail);
        }

        return values;
    }

    private static object? ReadValue(Field field, JsonElement value, string where, Func<string, Exception> fail)
    {
        switch (field.Kind)
        {
            case FieldKind.Number:
                return Number(field, value, where, fail);
            case FieldKind.OptionalNumber:
                return value.ValueKind == JsonValueKind.Null ? null : Number(field, value, where, fail);
            case FieldKind.OptionalInt:
                if (value.ValueKind == JsonValueKind.Null)
                {
                    return null;
                }

                return value.ValueKind == JsonValueKind.Number && value.TryGetInt32(out int integer)
                    ? integer
                    : throw fail($"{where} must be an integer or null");
            case FieldKind.Bool:
                return value.ValueKind is JsonValueKind.True or JsonValueKind.False ? value.GetBoolean() : throw fail($"{where} must be a boolean");
            case FieldKind.Choice:
                string name = value.ValueKind == JsonValueKind.String ? value.GetString() ?? "" : "";
                return field.Choices!.Contains(name) ? name : throw fail($"{where} must be one of {string.Join(", ", field.Choices!)}");
            case FieldKind.Pair:
            case FieldKind.Margin:
                int count = field.Kind == FieldKind.Pair ? 2 : 4;
                if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != count)
                {
                    throw fail($"{where} must be an array of {count} numbers");
                }

                return value.EnumerateArray().Select(item => Number(field, item, where, fail)).ToArray();
            case FieldKind.Events:
                var names = new List<string>();
                if (value.ValueKind != JsonValueKind.Array)
                {
                    throw fail($"{where} must be an array");
                }

                foreach (JsonElement item in value.EnumerateArray())
                {
                    string eventName = item.ValueKind == JsonValueKind.String ? item.GetString() ?? "" : "";
                    if (!ProbeEvents.Contains(eventName) || names.Contains(eventName))
                    {
                        throw fail($"{where} has unknown or repeated event '{eventName}' (expected {string.Join(", ", ProbeEvents)})");
                    }

                    names.Add(eventName);
                }

                return names;
            case FieldKind.Int:
                if (value.ValueKind != JsonValueKind.Number || !value.TryGetInt32(out int whole))
                {
                    throw fail($"{where} must be an integer");
                }

                return field.AllowNegative || whole >= field.Minimum ? whole : throw fail($"{where} must be at least {field.Minimum}");
            case FieldKind.FillList:
                return FillList(value, where, fail);
            case FieldKind.Navigation:
                return Navigation(value, where, fail);
        }

        throw fail($"{where}: unknown field kind {field.Kind}");
    }

    // 방향 순서(NavigationDirections)로 정렬해 돌려준다. 같은 원본은 같은 정규화 byte다.
    private static List<NavigationEntry> Navigation(JsonElement value, string where, Func<string, Exception> fail)
    {
        if (value.ValueKind != JsonValueKind.Object)
        {
            throw fail($"{where} must be an object keyed by direction");
        }

        var entries = new List<NavigationEntry>();
        foreach (JsonProperty property in value.EnumerateObject())
        {
            string at = $"{where} '{property.Name}'";
            if (!NavigationDirections.Contains(property.Name) || entries.Any(entry => entry.Direction == property.Name))
            {
                throw fail($"{at}: unknown or repeated direction (expected {string.Join(", ", NavigationDirections)})");
            }

            JsonElement rule = property.Value;
            if (rule.ValueKind != JsonValueKind.Object || rule.EnumerateObject().Any(item => item.Name is not ("rule" or "target")))
            {
                throw fail($"{at} must be {{rule, target}}");
            }

            string name = rule.TryGetProperty("rule", out JsonElement ruleName) && ruleName.ValueKind == JsonValueKind.String
                ? ruleName.GetString() ?? ""
                : throw fail($"{at}: missing 'rule'");
            if (!NavigationRules.Contains(name))
            {
                throw fail($"{at}: unknown rule '{name}' (expected {string.Join(", ", NavigationRules)})");
            }

            string target = "";
            if (rule.TryGetProperty("target", out JsonElement targetValue))
            {
                target = targetValue.ValueKind == JsonValueKind.String ? targetValue.GetString() ?? "" : throw fail($"{at}: 'target' must be a node id");
            }

            bool needsTarget = TargetedNavigationRules.Contains(name);
            if (needsTarget != (target.Length != 0))
            {
                throw fail(needsTarget ? $"{at}: rule {name} needs a 'target'" : $"{at}: rule {name} takes no 'target'");
            }

            entries.Add(new NavigationEntry(property.Name, name, target));
        }

        return [.. entries.OrderBy(entry => System.Array.IndexOf(NavigationDirections, entry.Direction))];
    }

    private static List<double[]> FillList(JsonElement value, string where, Func<string, Exception> fail)
    {
        if (value.ValueKind != JsonValueKind.Array)
        {
            throw fail($"{where} must be an array of [index, weight]");
        }

        var entries = new List<double[]>();
        foreach (JsonElement item in value.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.Array || item.GetArrayLength() != 2 || !item[0].TryGetInt32(out int index)
                || index < 0 || index >= MaxGridTracks || entries.Any(entry => entry[0] == index))
            {
                throw fail($"{where} entries must be [index, weight] with a unique index in 0..{MaxGridTracks - 1}");
            }

            if (item[1].ValueKind != JsonValueKind.Number || !double.IsFinite(item[1].GetDouble()) || item[1].GetDouble() < 0)
            {
                throw fail($"{where} weight must be a finite number that is not negative");
            }

            entries.Add([index, item[1].GetDouble()]);
        }

        return entries;
    }

    private static double Number(Field field, JsonElement value, string where, Func<string, Exception> fail)
    {
        if (value.ValueKind != JsonValueKind.Number || !double.IsFinite(value.GetDouble()))
        {
            throw fail($"{where} must be a finite number");
        }

        double number = value.GetDouble();
        return field.AllowNegative || number >= 0 ? number : throw fail($"{where} must not be negative");
    }

    /// <summary>정규화 JSON에 값 하나를 쓴다(키는 호출자가 정렬된 순서로 넘긴다).</summary>
    public static void WriteValue(Utf8JsonWriter writer, string key, object? value)
    {
        writer.WritePropertyName(key);
        switch (value)
        {
            case null:
                writer.WriteNullValue();
                break;
            case double number:
                writer.WriteNumberValue(number);
                break;
            case int integer:
                writer.WriteNumberValue(integer);
                break;
            case bool flag:
                writer.WriteBooleanValue(flag);
                break;
            case string text:
                writer.WriteStringValue(text);
                break;
            case double[] numbers:
                writer.WriteStartArray();
                foreach (double item in numbers)
                {
                    writer.WriteNumberValue(item);
                }

                writer.WriteEndArray();
                break;
            case List<string> names:
                writer.WriteStartArray();
                foreach (string item in names)
                {
                    writer.WriteStringValue(item);
                }

                writer.WriteEndArray();
                break;
            case List<double[]> entries:
                writer.WriteStartArray();
                foreach (double[] entry in entries)
                {
                    writer.WriteStartArray();
                    writer.WriteNumberValue((int)entry[0]);
                    writer.WriteNumberValue(entry[1]);
                    writer.WriteEndArray();
                }

                writer.WriteEndArray();
                break;
            case List<NavigationEntry> rules:
                writer.WriteStartObject();
                foreach (NavigationEntry entry in rules)
                {
                    writer.WriteStartObject(entry.Direction);
                    writer.WriteString("rule", entry.Rule);
                    writer.WriteString("target", entry.Target);
                    writer.WriteEndObject();
                }

                writer.WriteEndObject();
                break;
            default:
                throw new InvalidOperationException($"unsupported parity value type {value.GetType()}");
        }
    }

    /// <summary>필드 값들을 C++ 지정 초기화 식(<c>{.a = 1, .b = 2}</c>)으로 쓴다. 표 순서가 멤버 선언 순서다.</summary>
    public static string Initializer(Field[] fields, SortedDictionary<string, object?> values)
    {
        var parts = new List<string>();
        foreach (Field field in fields)
        {
            object? value = values[field.Key];
            switch (field.Kind)
            {
                case FieldKind.Number:
                    parts.Add($".{field.Member} = {Float((double)value!)}");
                    break;
                case FieldKind.OptionalNumber:
                    parts.Add($".{field.Member} = {(value is double number ? Float(number) : "NoSize")}");
                    break;
                case FieldKind.OptionalInt:
                    if (value is int integer)
                    {
                        string flag = "has" + char.ToUpperInvariant(field.Member[0]) + field.Member[1..];
                        parts.Add($".{flag} = true, .{field.Member} = {integer.ToString(CultureInfo.InvariantCulture)}");
                    }

                    break;
                case FieldKind.Bool:
                    parts.Add($".{field.Member} = {((bool)value! ? "true" : "false")}");
                    break;
                case FieldKind.Choice:
                    parts.Add($".{field.Member} = {field.CppEnum}::{value}");
                    break;
                case FieldKind.Pair:
                case FieldKind.Margin:
                    parts.Add($".{field.Member} = {{{string.Join(", ", ((double[])value!).Select(Float))}}}");
                    break;
                case FieldKind.Events:
                    var names = (List<string>)value!;
                    parts.Add($".{field.Member} = {(names.Count == 0 ? "0" : string.Join(" | ", names.Select(name => $"EventBit(ParityEvent::{name})")))}");
                    break;
                case FieldKind.Int:
                    parts.Add($".{field.Member} = {((int)value!).ToString(CultureInfo.InvariantCulture)}");
                    break;
                case FieldKind.FillList:
                    var entries = (List<double[]>)value!;
                    int count = entries.Count == 0 ? 0 : (int)entries.Max(entry => entry[0]) + 1;
                    var weights = new double[count];
                    foreach (double[] entry in entries)
                    {
                        weights[(int)entry[0]] = entry[1];
                    }

                    parts.Add($".{field.Member} = {{{string.Join(", ", weights.Select(Float))}}}");
                    break;
                case FieldKind.Navigation:
                    // 빠진 방향은 C++ 기본값(Escape, 대상 없음)이다. 규칙이 하나도 없으면 두 멤버 모두 쓰지 않는다.
                    var rules = (List<NavigationEntry>)value!;
                    if (rules.Count == 0)
                    {
                        break;
                    }

                    var ruleNames = new List<string>();
                    var targets = new List<string>();
                    foreach (string direction in NavigationDirections)
                    {
                        NavigationEntry? entry = rules.FirstOrDefault(item => item.Direction == direction);
                        ruleNames.Add($"ParityNavRule::{entry?.Rule ?? "Escape"}");
                        targets.Add($"\"{entry?.Target ?? ""}\"");
                    }

                    parts.Add($".{field.Member}Rule = {{{string.Join(", ", ruleNames)}}}, .{field.Member}Target = {{{string.Join(", ", targets)}}}");
                    break;
            }
        }

        return "{" + string.Join(", ", parts) + "}";
    }

    /// <summary>float 최단 왕복 표기다(소수점이 없으면 ".0"을 붙인다).</summary>
    public static string Float(double value)
    {
        string text = ((float)value).ToString("R", CultureInfo.InvariantCulture);
        if (!text.Contains('.') && !text.Contains('E'))
        {
            text += ".0";
        }

        return text + "f";
    }
}
