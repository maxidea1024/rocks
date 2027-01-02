using System.Globalization;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Rocks.MetaCompiler;

// 필드의 복제 지정자다(Docs/Design/GameNetworking 6.2·6.16절 — 런타임 Meta/FieldNetMeta.h). 비어 있거나 0인 칸은 지정하지 않은 것이다. 숫자는
// 지정자에 쓴 토큰 그대로 둔다(생성 코드와 descriptor가 같은 값을 낸다).
internal sealed record NetFieldSpec
{
    public static readonly NetFieldSpec None = new();

    public bool Replicated { get; init; }

    public string Condition { get; init; } = "";

    public string Group { get; init; } = "";

    public string RangeMinimum { get; init; } = "";

    public string RangeMaximum { get; init; } = "";

    public string Precision { get; init; } = "";

    public string Quantize { get; init; } = "";

    public uint Bits { get; init; }

    public uint MaxCount { get; init; }

    // 컨테이너에 든 문자열 하나(Map의 키 포함)의 byte 상한이다.
    public uint MaxElementBytes { get; init; }

    public bool Predicted { get; init; }

    // 클라이언트가 이 값을 보낸 tick을 화면에 보일 때 쓴다(9.25절).
    public bool AtViewTime { get; init; }

    public bool Split { get; init; }

    // struct 필드의 갱신에서 바뀌지 않은 멤버를 뺀다(7.72절).
    public bool Delta { get; init; }

    // 입력 struct의 멤버다: 기본값이 아니면 그 tick에 눌린 것이다(9.19절).
    public bool Edge { get; init; }

    // 클라이언트에서 값이 바뀐 뒤 부르는 같은 클래스의 함수 이름이다. 파생 모듈은 기반의 함수표에서 물려받으므로 descriptor에 싣지 않는다.
    public string OnReplicated { get; init; } = "";

    public bool IsEmpty => this == None;

    // 값을 줄이는 지정자가 하나라도 있는지다.
    public bool HasValueSpecifier => RangeMinimum.Length != 0 || Precision.Length != 0 || Quantize.Length != 0 || Bits != 0 || MaxCount != 0 ||
        MaxElementBytes != 0;

    // 클래스 필드에만 쓰는 지정자가 하나라도 있는지다.
    public bool HasFieldSpecifier => Replicated || Condition.Length != 0 || Group.Length != 0 || Predicted || AtViewTime || Split || Delta || OnReplicated.Length != 0;
}

// 복제 지정자의 해석·검사·생성·descriptor다. 오류 번호는 6.16절의 표를 따른다.
internal static partial class NetSpecifiers
{
    public const uint MinComponentBits = 4;
    public const uint MaxComponentBits = 20;
    public const uint MaxElementCount = 65535;
    private const int MaxFields = 256;
    private const int MaxGroups = 8;
    private const double MaxFixedSteps = 4294967295.0;

    private static readonly string[] FlagKeys = ["Replicated", "Predicted", "NetAtViewTime", "NetSplit", "NetDelta", "NetEdge"];
    private static readonly string[] TextKeys = ["OnReplicated", "NetCondition", "NetGroup", "NetRange", "NetQuantize"];
    private static readonly string[] NumberKeys = ["NetPrecision", "NetBits", "NetMaxCount", "NetMaxElementBytes"];
    private static readonly string[] Conditions = ["OwnerOnly", "SkipOwner", "InitialOnly"];
    private static readonly string[] DeltaContainers = ["NetArray", "NetList", "NetMap", "NetSet"];
    private static readonly string[] QuantizeModes = ["Full", "Direction", "Scale"];
    private static readonly string[] IntegerKinds = ["Int8", "Int16", "Int32", "Int64", "UInt8", "UInt16", "UInt32", "UInt64"];

    // 복제할 수 없는 값 종류다(6.16절). 새 종류는 복제 직렬화기를 만들 때 뺀다.
    private static readonly string[] UnsupportedKinds = ["Opaque", "Digest256", "InstancedStruct", "PropertyBag"];

    private static readonly string[] DescriptorKeys =
        ["replicated", "order", "condition", "group", "rangeMinimum", "rangeMaximum", "precision", "quantize", "bits", "maxCount", "maxElementBytes",
            "predicted", "atViewTime", "split", "delta", "edge"];

    // 입력 struct에 둘 수 있는 값 종류다(RMC3508). 크기가 늘 같고, 잃어도 되는 frame에 이름 표 없이 실을 수 있는 것이다.
    private static readonly string[] InputKinds = ["Bool", .. IntegerKinds, "Float32", "Float64", "Enum", "Guid", "Struct", "WeakObjectReference"];

    // struct 값 가운데 스스로 줄이는 방법을 아는 수학 타입이다(6.3절 표).
    private enum MathShape
    {
        None,
        Vector,
        Rotation,
        Angles,
        Transform
    }

    public static bool IsFlagKey(string key) => FlagKeys.Contains(key);

    public static bool IsTextKey(string key) => TextKeys.Contains(key);

    public static bool IsNumberKey(string key) => NumberKeys.Contains(key);

    // 값을 줄이는 지정자인지다. struct 멤버와 매개변수는 이것만 받는다.
    public static bool IsValueKey(string key) => key is "NetRange" or "NetQuantize" || NumberKeys.Contains(key);

    [GeneratedRegex(@"^(?<minimum>-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?)\.\.(?<maximum>-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?)$", RegexOptions.CultureInvariant)]
    private static partial Regex RangePattern();

    // 지정자 값의 모양을 본다(RMC3500). 필드 종류와 맞는지는 Validate가 본다.
    public static NetFieldSpec Parse(IReadOnlySet<string> flags, IReadOnlyDictionary<string, string> texts, IReadOnlyDictionary<string, string> numbers,
        string symbol)
    {
        MetadataException Invalid(string message, string hint) => new($"{symbol}: {message}", "RMC3500", hint);
        string Choice(string key, string[] choices)
        {
            string value = texts.GetValueOrDefault(key) ?? "";
            return !texts.ContainsKey(key) || choices.Contains(value) ? value
                : throw Invalid($"{key} = \"{value}\" is unknown", $"Use one of {string.Join(", ", choices)}.");
        }

        string Identifier(string key, string hint)
        {
            string value = texts.GetValueOrDefault(key) ?? "";
            return !texts.ContainsKey(key) || Specifiers.IsAsciiIdentifier(value) ? value
                : throw Invalid($"{key} must be an ASCII identifier: \"{value}\"", hint);
        }

        uint Count(string key, uint minimum, uint maximum)
        {
            if (!numbers.TryGetValue(key, out string? token))
            {
                return 0;
            }

            return uint.TryParse(token, NumberStyles.None, CultureInfo.InvariantCulture, out uint value) && value >= minimum && value <= maximum ? value
                : throw Invalid($"{key} = {token} is out of range", $"{key} is an integer from {minimum} to {maximum}.");
        }

        string rangeMinimum = "";
        string rangeMaximum = "";
        if (texts.TryGetValue("NetRange", out string? range))
        {
            Match match = RangePattern().Match(range);
            if (!match.Success)
            {
                throw Invalid($"NetRange = \"{range}\" is not a range", "Write NetRange = \"<minimum>..<maximum>\", for example \"0..100\".");
            }

            rangeMinimum = match.Groups["minimum"].Value;
            rangeMaximum = match.Groups["maximum"].Value;
        }

        string precision = numbers.GetValueOrDefault("NetPrecision") ?? "";
        if (precision.Length != 0 && !(EditorSpecifiers.ParseReal(precision) is > 0.0 and < double.PositiveInfinity))
        {
            throw Invalid($"NetPrecision = {precision} is not a positive number", "NetPrecision is the smallest step kept on the network, for example 0.01.");
        }

        return new NetFieldSpec
        {
            Replicated = flags.Contains("Replicated"),
            Predicted = flags.Contains("Predicted"),
            AtViewTime = flags.Contains("NetAtViewTime"),
            Split = flags.Contains("NetSplit"),
            Delta = flags.Contains("NetDelta"),
            Edge = flags.Contains("NetEdge"),
            Condition = Choice("NetCondition", Conditions),
            Quantize = Choice("NetQuantize", QuantizeModes),
            Group = Identifier("NetGroup", "NetGroup names a connection group, for example \"RedTeam\"."),
            OnReplicated = Identifier("OnReplicated", "OnReplicated names a member function of the class."),
            RangeMinimum = rangeMinimum,
            RangeMaximum = rangeMaximum,
            Precision = precision,
            Bits = Count("NetBits", MinComponentBits, MaxComponentBits),
            MaxCount = Count("NetMaxCount", 1, MaxElementCount),
            MaxElementBytes = Count("NetMaxElementBytes", 1, MaxElementCount)
        };
    }

    // 모듈이 선언한 필드의 자리·종류·조합을 보고 선언 순서를 정한다. 종류 해석(ResolveKind)과 상속 필드 펼치기 뒤에 부른다.
    public static void Validate(IEnumerable<ClassModel> models, Func<string, ClassModel> find)
    {
        foreach (ClassModel model in models)
        {
            foreach (FieldModel field in model.OwnFields)
            {
                CheckDeltaContainer(model, field);
            }

            uint order = 0;
            foreach (FieldModel field in model.OwnFields.Where(own => !own.Spec.Net.IsEmpty))
            {
                field.NetOrder = field.Spec.Net.Replicated ? order++ : 0;
                CheckPlace(model, field);
                CheckKind(field, find);
                CheckCombination(field, find);
            }

            CheckCounts(model);
            if (model.NetInput)
            {
                CheckInput(model, model, find);
            }
        }
    }

    // 입력 struct의 멤버를 담은 struct 안까지 본다(RMC3508). struct의 순환은 앞에서 막았다.
    private static void CheckInput(ClassModel input, ClassModel holder, Func<string, ClassModel> find)
    {
        if (holder.Fields.Count == 0)
        {
            throw new MetadataException($"{holder.Name}: a NetInput struct needs at least one value", "RMC3508",
                "Add the ROCKS_PROPERTY members that the controlling client sends every tick.").At(input.Site);
        }

        foreach (FieldModel field in holder.Fields)
        {
            if (field.HasElement || !InputKinds.Contains(field.TargetKind))
            {
                string message = $"{field.Owner}::{field.Name}: {(field.HasElement ? "a container" : field.TargetKind)} cannot be in NetInput struct {input.Name}";
                throw new MetadataException(message, "RMC3508",
                    "An input has a fixed size; use bool, numbers, enums, Guid, WeakObjectRef and structs of them, and send anything else in an RPC.")
                    .At(ReferenceEquals(input, holder) ? field.Site : input.Site);
            }

            if (field.TargetKind != "Struct" || ShapeOf(field, find) != MathShape.None)
            {
                continue;
            }

            ClassModel nested = find(field.Reference!);
            if (nested.NetInput)
            {
                throw new MetadataException($"{field.Owner}::{field.Name}: NetInput struct {nested.Name} cannot be a member of another input", "RMC3508",
                    "Only the outermost struct is an input; hold a plain ROCKS_STRUCT, or derive from the input.").At(ReferenceEquals(input, holder) ? field.Site : input.Site);
            }

            CheckInput(input, nested, find);
        }
    }

    private static MetadataException Rejected(FieldModel field, string message, string rule, string hint) =>
        new MetadataException($"{field.Owner}::{field.Name}: {message}", rule, hint).At(field.Site);

    // 형식이 원소 단위로 복제하는 컨테이너면 그 이름과 대신 쓸 보통 컨테이너의 이름이다. 아니면 null이다.
    public static (string Container, string Plain)? DeltaContainerOf(string spelling)
    {
        spelling = spelling.TrimStart();
        spelling = spelling.StartsWith("::", StringComparison.Ordinal) ? spelling[2..] : spelling;
        string? container = DeltaContainers.FirstOrDefault(name => spelling.StartsWith($"rocks::{name}<", StringComparison.Ordinal));
        return container is null ? null : (container, container switch { "NetMap" => "OrderedMap", "NetSet" => "OrderedSet", _ => "Array" });
    }

    // 원소 단위로 복제하는 컨테이너는 복제하는 클래스 필드에만 쓴다(RMC3506). 다른 자리에서는 변경을 알릴 곳이 없다.
    private static void CheckDeltaContainer(ClassModel model, FieldModel field)
    {
        if ((!model.IsStruct && field.Spec.Net.Replicated) || DeltaContainerOf(field.NativeSpelling) is not (string container, string plain))
        {
            return;
        }

        throw Rejected(field, model.IsStruct ? $"{container} cannot be a struct member" : $"{container} needs Replicated", "RMC3506",
            $"{container} sends its changed elements and is only for Replicated class fields; use rocks::{plain} here.");
    }

    private static void CheckPlace(ClassModel model, FieldModel field)
    {
        NetFieldSpec net = field.Spec.Net;
        if (model.IsStruct)
        {
            if (net.HasFieldSpecifier)
            {
                throw Rejected(field, "a struct member cannot be replicated on its own", "RMC3501",
                    "Mark the class field that holds the struct as Replicated; members take only NetRange, NetPrecision, NetQuantize, NetBits, NetMaxCount and NetMaxElementBytes.");
            }

            if (net.Edge && !model.NetInput)
            {
                throw Rejected(field, "NetEdge needs a NetInput struct", "RMC3501",
                    "Put NetEdge on a direct member of a ROCKS_STRUCT(NetInput); it marks a press that happens in one tick.");
            }
        }
        else if (net.Edge)
        {
            throw Rejected(field, "NetEdge needs a NetInput struct", "RMC3501",
                "Put NetEdge on a direct member of a ROCKS_STRUCT(NetInput); it marks a press that happens in one tick.");
        }
        else if (!net.Replicated)
        {
            throw Rejected(field, "network specifiers need Replicated", "RMC3501", "Add Replicated, or remove the network specifiers.");
        }

        string? place = field.IsEvent ? "an Event field" : field.Bitfield ? "a bitfield" : field.Spec.EditorOnly ? "an EditorOnly field"
            : field.Spec.Subobject ? "a Subobject field" : null;
        if (place is not null)
        {
            throw Rejected(field, $"{place} cannot be replicated", "RMC3501",
                field.IsEvent ? "Events are not values; call a remote function instead."
                : field.Bitfield ? "A bitfield has no address; use a bool."
                : field.Spec.EditorOnly ? "Editor-only fields are not in game builds."
                : "Declared subobjects exist on both sides already; replicate the fields of the subobject.");
        }
    }

    private static MathShape ShapeOf(FieldModel field, Func<string, ClassModel> find)
    {
        if (!field.StructTarget || field.Reference is not string structure)
        {
            return MathShape.None;
        }

        return find(structure).Binds switch
        {
            "rocks::Vector3<float>" or "rocks::Vector3<double>" => MathShape.Vector,
            "rocks::Quaternion<float>" or "rocks::Quaternion<double>" => MathShape.Rotation,
            "rocks::Rotator<float>" or "rocks::Rotator<double>" => MathShape.Angles,
            "rocks::Transform" => MathShape.Transform,
            _ => MathShape.None
        };
    }

    // 값 종류와 값 지정자가 맞는지 본다. RPC의 매개변수도 이 규칙을 쓴다(RpcSpecifiers).
    public static void CheckKind(FieldModel field, Func<string, ClassModel> find)
    {
        NetFieldSpec net = field.Spec.Net;
        string kind = field.TargetKind;
        if (UnsupportedKinds.Contains(kind) || (field.KeyKind is string key && UnsupportedKinds.Contains(key)))
        {
            throw Rejected(field, $"{(UnsupportedKinds.Contains(kind) ? kind : field.KeyKind)} values cannot be replicated", "RMC3502",
                "Replicate a value type of a known shape, for example a ROCKS_STRUCT.");
        }

        MathShape shape = ShapeOf(field, find);
        bool integer = IntegerKinds.Contains(kind);
        bool real = kind is "Float32" or "Float64";
        if (field.StructTarget && shape == MathShape.None && !field.HasElement && net.HasValueSpecifier)
        {
            throw Rejected(field, "a struct takes its network value specifiers from its members", "RMC3502",
                "Put NetRange, NetPrecision, NetQuantize, NetBits, NetMaxCount and NetMaxElementBytes on the ROCKS_PROPERTY members of the struct.");
        }

        if (net.RangeMinimum.Length != 0)
        {
            CheckRange(field, kind, integer, real);
        }

        if (net.Precision.Length != 0 && (!(real || shape is MathShape.Vector or MathShape.Transform) || net.Quantize.Length != 0))
        {
            throw Rejected(field, "NetPrecision needs a real number, a vector or a transform and no NetQuantize", "RMC3502",
                "Use NetBits for rotations and directions, and NetRange for integers.");
        }

        bool quantizable = net.Quantize switch
        {
            "Full" => shape != MathShape.None || real,
            "Direction" or "Scale" => shape == MathShape.Vector,
            _ => true
        };
        if (!quantizable)
        {
            throw Rejected(field, $"NetQuantize = \"{net.Quantize}\" does not apply to this type", "RMC3502",
                "Full applies to real numbers, vectors, rotations and transforms; Direction and Scale apply to vectors.");
        }

        bool reduced = net.Quantize == "Direction" || (shape is MathShape.Rotation or MathShape.Transform && net.Quantize != "Full");
        if (net.Bits != 0 && !reduced)
        {
            throw Rejected(field, "NetBits needs a rotation, a transform or a direction", "RMC3502",
                "NetBits is the size of one component of a quaternion or of a vector with NetQuantize = \"Direction\".");
        }

        if (net.MaxCount != 0)
        {
            if (!(field.IsCounted || (!field.HasElement && kind is "Utf8String" or "Text")))
            {
                throw Rejected(field, "NetMaxCount needs a String, a Text, an Array, a Set or a Map", "RMC3502", "Remove NetMaxCount.");
            }

            if (field.IsCounted && net.MaxCount > field.MaxElements)
            {
                throw Rejected(field, $"NetMaxCount = {net.MaxCount} is larger than MaxElements = {field.MaxElements}", "RMC3502",
                    "The container can never hold that many elements; lower NetMaxCount.");
            }
        }

        bool holdsText = field.HasElement && (kind is "Utf8String" or "Text" || field.KeyKind is "Utf8String" or "Text");
        if (net.MaxElementBytes != 0 && !holdsText)
        {
            throw Rejected(field, "NetMaxElementBytes needs a container that holds String or Text", "RMC3502",
                "It limits each string in the container. For a String or Text field use NetMaxCount.");
        }
    }

    private static void CheckRange(FieldModel field, string kind, bool integer, bool real)
    {
        NetFieldSpec net = field.Spec.Net;
        if (integer)
        {
            if (!TryInteger(net.RangeMinimum, kind, out decimal minimum) || !TryInteger(net.RangeMaximum, kind, out decimal maximum))
            {
                throw Rejected(field, $"NetRange \"{net.RangeMinimum}..{net.RangeMaximum}\" does not fit in the field type", "RMC3502",
                    "Both ends must be integers of the field type.");
            }

            if (minimum >= maximum)
            {
                throw Rejected(field, "NetRange is empty", "RMC3500", "The minimum must be less than the maximum.");
            }

            return;
        }

        if (!real)
        {
            throw Rejected(field, "NetRange needs a number", "RMC3502", "NetRange applies to integers and real numbers, and to containers of them.");
        }

        if (net.Precision.Length == 0)
        {
            throw Rejected(field, "NetRange on a real number needs NetPrecision", "RMC3502", "Add NetPrecision, the smallest step kept on the network.");
        }

        double low = EditorSpecifiers.ParseReal(net.RangeMinimum);
        double high = EditorSpecifiers.ParseReal(net.RangeMaximum);
        if (!(low < high) || !double.IsFinite(high - low))
        {
            throw Rejected(field, "NetRange is empty or too large", "RMC3500", "The minimum must be less than the maximum.");
        }

        if (kind == "Float32" && (low < -float.MaxValue || high > float.MaxValue))
        {
            throw Rejected(field, $"NetRange \"{net.RangeMinimum}..{net.RangeMaximum}\" does not fit in the field type", "RMC3502",
                "Both ends must fit in a 32-bit real number.");
        }

        if (Math.Ceiling((high - low) / EditorSpecifiers.ParseReal(net.Precision)) > MaxFixedSteps)
        {
            throw Rejected(field, "NetRange has more than 2^32 steps of NetPrecision", "RMC3502", "Raise NetPrecision, or remove both specifiers.");
        }
    }

    private static bool TryInteger(string token, string kind, out decimal value)
    {
        value = 0;
        return EditorSpecifiers.IsIntegerToken(token) &&
            decimal.TryParse(token, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out value) && SchemaValidator.FitsEditInteger(value, kind);
    }

    private static void CheckCombination(FieldModel field, Func<string, ClassModel> find)
    {
        NetFieldSpec net = field.Spec.Net;
        if (net.Predicted && (net.Condition is "SkipOwner" or "InitialOnly" || net.Group.Length != 0))
        {
            throw Rejected(field, $"Predicted cannot be combined with {(net.Group.Length != 0 ? "NetGroup" : net.Condition)}", "RMC3503",
                "The connection that controls the object predicts the field, so it must always receive it.");
        }

        if (net.AtViewTime && net.Condition == "InitialOnly")
        {
            throw Rejected(field, "NetAtViewTime cannot be combined with InitialOnly", "RMC3503",
                "The field is sent only with the object and never changes, so there is nothing to wait for; remove NetAtViewTime.");
        }

        if (net.Split && (field.Kind != "Struct" || net.HasValueSpecifier))
        {
            throw Rejected(field, "NetSplit needs a struct field without value specifiers", "RMC3503",
                "NetSplit gives every member of a struct its own change bit; put the value specifiers on the members.");
        }

        if (net.Split && ShapeOf(field, find) != MathShape.None)
        {
            throw Rejected(field, "NetSplit does not apply to vectors, rotations and transforms", "RMC3503",
                "They are sent as one reduced value; remove NetSplit.");
        }

        if (net.Delta && net.Split)
        {
            throw Rejected(field, "NetDelta cannot be combined with NetSplit", "RMC3503",
                "NetSplit already sends the members on their own; NetDelta keeps the struct one value.");
        }

        if (net.Delta && (field.Kind != "Struct" || net.HasValueSpecifier || ShapeOf(field, find) != MathShape.None))
        {
            throw Rejected(field, "NetDelta needs a struct field without value specifiers", "RMC3503",
                "NetDelta leaves the unchanged members of a struct out of an update; vectors, rotations and transforms are one value.");
        }
    }

    // 상속 필드를 포함한 수의 상한이다. NetSplit으로 늘어나는 것은 schema를 만들 때 본다.
    private static void CheckCounts(ClassModel model)
    {
        FieldModel[] fields = [.. model.Fields.Where(field => field.Spec.Net.Replicated)];
        if (fields.Length > MaxFields)
        {
            throw new MetadataException($"{model.Name}: {fields.Length} replicated fields, at most {MaxFields} are allowed", "RMC3505",
                "Group the fields in structs, or move some of them to a component.").At(model.Site);
        }

        string[] groups = [.. fields.Select(field => field.Spec.Net.Group).Where(group => group.Length != 0).Distinct(StringComparer.Ordinal)];
        if (groups.Length > MaxGroups)
        {
            throw new MetadataException($"{model.Name}: {groups.Length} NetGroup names, at most {MaxGroups} are allowed", "RMC3505",
                "Reuse a group, or move some fields to a component.").At(model.Site);
        }
    }

    // FieldNetMeta의 지정 초기화다(칸 순서는 Meta/FieldNetMeta.h 선언 순서 — 바꾸면 여기와 같이 바꾼다). view는 문자열을 Span<const char> 식으로 바꾼다.
    public static string Initializer(FieldModel field, Func<string, string> view)
    {
        NetFieldSpec net = field.Spec.Net;
        List<string> cells = [];
        void Cell(bool set, string name, string value)
        {
            if (set)
            {
                cells.Add($".{name} = {value}");
            }
        }

        bool range = net.RangeMinimum.Length != 0;
        bool integer = IntegerKinds.Contains(field.TargetKind);
        Cell(net.Condition.Length != 0, "condition", $"NetFieldCondition::{net.Condition}");
        Cell(net.Quantize.Length != 0, "quantize", $"NetQuantizeMode::{net.Quantize}");
        Cell(net.Predicted, "predicted", "true");
        Cell(net.AtViewTime, "atViewTime", "true");
        Cell(net.Split, "split", "true");
        Cell(net.Delta, "delta", "true");
        Cell(net.Edge, "edge", "true");
        Cell(range, "hasRange", "true");
        Cell(field.NetOrder != 0, "order", $"{field.NetOrder}u");
        Cell(net.Group.Length != 0, "group", view(net.Group));
        if (range && integer)
        {
            decimal minimum = decimal.Parse(net.RangeMinimum, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture);
            decimal maximum = decimal.Parse(net.RangeMaximum, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture);
            // 음수는 2의 보수 bit 그대로다.
            ulong bits = minimum < 0 ? unchecked((ulong)(long)minimum) : (ulong)minimum;
            Cell(bits != 0, "integerMinimum", $"0x{bits:x16}ull");
            Cell(true, "integerSpan", $"{(ulong)(maximum - minimum)}ull");
        }
        else if (range)
        {
            Cell(true, "realMinimum", Real(net.RangeMinimum));
            Cell(true, "realMaximum", Real(net.RangeMaximum));
        }

        Cell(net.Precision.Length != 0, "precision", Real(net.Precision));
        Cell(net.Bits != 0, "componentBits", $"{net.Bits}u");
        Cell(net.MaxCount != 0, "maxCount", $"{net.MaxCount}u");
        Cell(net.MaxElementBytes != 0, "maxElementBytes", $"{net.MaxElementBytes}u");
        return $"{{{string.Join(", ", cells)}}}";
    }

    // 두 자리 표기를 하나로 만든 double 리터럴이다(가장 짧은 왕복 표기).
    public static string Real(string token)
    {
        if (token.Length == 0)
        {
            return "0.0";
        }

        string text = EditorSpecifiers.ParseReal(token).ToString("R", CultureInfo.InvariantCulture);
        return text.AsSpan().IndexOfAny('.', 'E') < 0 ? text + ".0" : text;
    }

    // descriptor 필드 항목의 net 칸이다. 지정자가 없으면 null이다.
    public static void Write(Utf8JsonWriter json, FieldModel field)
    {
        NetFieldSpec net = field.Spec.Net;
        if (net.IsEmpty)
        {
            json.WriteNull("net");
            return;
        }

        json.WriteStartObject("net");
        json.WriteBoolean("replicated", net.Replicated);
        json.WriteNumber("order", field.NetOrder);
        json.WriteString("condition", net.Condition);
        json.WriteString("group", net.Group);
        json.WriteString("rangeMinimum", net.RangeMinimum);
        json.WriteString("rangeMaximum", net.RangeMaximum);
        json.WriteString("precision", net.Precision);
        json.WriteString("quantize", net.Quantize);
        json.WriteNumber("bits", net.Bits);
        json.WriteNumber("maxCount", net.MaxCount);
        json.WriteNumber("maxElementBytes", net.MaxElementBytes);
        json.WriteBoolean("predicted", net.Predicted);
        json.WriteBoolean("atViewTime", net.AtViewTime);
        json.WriteBoolean("split", net.Split);
        json.WriteBoolean("delta", net.Delta);
        json.WriteBoolean("edge", net.Edge);
        json.WriteEndObject();
    }

    // descriptor의 net 칸을 읽는다. 원본 선언의 검사를 거친 값이므로 모양과 자리만 다시 본다.
    public static NetFieldSpec Read(JsonElement field, bool isStruct, Func<string, MetadataException> invalid, out uint order)
    {
        order = 0;
        JsonElement value = field.GetProperty("net");
        if (value.ValueKind == JsonValueKind.Null)
        {
            return NetFieldSpec.None;
        }

        if (value.ValueKind != JsonValueKind.Object ||
            !value.EnumerateObject().Select(property => property.Name).Order(StringComparer.Ordinal).SequenceEqual(DescriptorKeys.Order(StringComparer.Ordinal)))
        {
            throw invalid("field net");
        }

        string Text(string key) => value.GetProperty(key).GetString() ?? throw invalid("field net " + key);
        uint Number(string key) => value.GetProperty(key).TryGetUInt32(out uint number) ? number : throw invalid("field net " + key);
        string minimum = Text("rangeMinimum");
        string maximum = Text("rangeMaximum");
        Dictionary<string, string> texts = new(StringComparer.Ordinal);
        Dictionary<string, string> numbers = new(StringComparer.Ordinal);
        HashSet<string> flags = new(StringComparer.Ordinal);
        void Add(Dictionary<string, string> target, string key, string text)
        {
            if (text.Length != 0)
            {
                target.Add(key, text);
            }
        }

        void AddCount(string key, string property)
        {
            uint count = Number(property);
            Add(numbers, key, count != 0 ? count.ToString(CultureInfo.InvariantCulture) : "");
        }

        void Flag(string key, string property)
        {
            if (value.GetProperty(property).GetBoolean())
            {
                flags.Add(key);
            }
        }

        Flag("Replicated", "replicated");
        Flag("Predicted", "predicted");
        Flag("NetAtViewTime", "atViewTime");
        Flag("NetSplit", "split");
        Flag("NetDelta", "delta");
        Flag("NetEdge", "edge");
        Add(texts, "NetCondition", Text("condition"));
        Add(texts, "NetGroup", Text("group"));
        Add(texts, "NetQuantize", Text("quantize"));
        Add(texts, "NetRange", minimum.Length + maximum.Length == 0 ? "" : $"{minimum}..{maximum}");
        Add(numbers, "NetPrecision", Text("precision"));
        AddCount("NetBits", "bits");
        AddCount("NetMaxCount", "maxCount");
        AddCount("NetMaxElementBytes", "maxElementBytes");
        NetFieldSpec net;
        try
        {
            net = Parse(flags, texts, numbers, "field net");
        }
        catch (MetadataException exception)
        {
            // 원본 선언의 오류가 아니라 descriptor가 틀린 것이다.
            throw invalid(exception.Message);
        }

        order = Number("order");
        if (net.IsEmpty || net.Replicated == isStruct || (isStruct ? net.HasFieldSpecifier : net.Edge))
        {
            throw invalid("field net");
        }

        return net;
    }
}
