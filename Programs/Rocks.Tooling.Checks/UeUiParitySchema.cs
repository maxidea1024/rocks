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
    }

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
        string? DefaultFrom = null)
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

    /// <summary>자식을 하나까지만 받는 마디다.</summary>
    public static readonly string[] SingleChildTypes = ["Probe", "Box"];

    private static readonly Field[] AlignFields =
    [
        new("padding", FieldKind.Margin, new double[] { 0, 0, 0, 0 }),
        new("hAlign", FieldKind.Choice, "Fill", Aligns, "ParityAlign"),
        new("vAlign", FieldKind.Choice, "Fill", Aligns, "ParityAlign"),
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

    /// <summary>부모 종류별 slot 표다. 표에 없는 부모 아래에는 slot을 둘 수 없다.</summary>
    public static readonly Dictionary<string, Field[]> Slots = new()
    {
        ["VStack"] = StackSlot,
        ["HStack"] = StackSlot,
        ["Overlay"] = OverlaySlot,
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
        }

        throw fail($"{where}: unknown field kind {field.Kind}");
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
