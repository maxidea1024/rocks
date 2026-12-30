using System.Globalization;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace Rocks.MetaCompiler;

// 함수의 RPC 지정자다(Docs/Design/GameNetworking 8.1·8.10절 — 런타임 Meta/FunctionNetMeta.h). Target이 ""이면 RPC가 아니다. 숫자는 지정자에 쓴 토큰
// 그대로 둔다.
internal sealed record RpcFunctionSpec
{
    public static readonly RpcFunctionSpec None = new();

    // Server·OwnerClient·AllClients다.
    public string Target { get; init; } = "";

    public bool Reliable { get; init; }

    public bool SkipOwner { get; init; }

    // 초당 횟수(NetRateLimit)다. ""이면 엔진 기본값을 쓴다.
    public string RateLimit { get; init; } = "";

    // 0이면 엔진 기본값을 쓴다.
    public uint Burst { get; init; }

    // 서버가 부르기 전에 묻는 같은 클래스의 함수 이름이다. 없으면 ""다.
    public string Validate { get; init; } = "";

    public bool IsRpc => Target.Length != 0;
}

// 보내는 함수(ROCKS_RPC_SENDER) 하나다: Name은 선언하는 함수, Rpc는 매크로에 쓴 `클래스::함수` 철자다.
internal sealed record RpcSenderModel(string Name, string Rpc, SourceSite Site)
{
    // Rpc의 마지막 마디다.
    public string Function => Rpc[(Rpc.LastIndexOf(':') + 1)..];
}

// RPC 지정자의 해석·검사·생성·descriptor다. 오류 번호는 8.10절의 표를 따른다.
internal static partial class RpcSpecifiers
{
    // 기반을 합친 클래스 하나의 RPC 수 상한이다(런타임 MaxTypeRpcs — TypeSchema.h와 같다).
    public const int MaxRpcs = 256;

    public const uint MaxBurst = 65535;

    private static readonly string[] FlagKeys = ["Reliable", "Unreliable", "SkipOwner"];
    private static readonly string[] TextKeys = ["Rpc", "Validate"];
    private static readonly string[] NumberKeys = ["NetRateLimit", "NetBurst"];
    private static readonly string[] Targets = ["Server", "OwnerClient", "AllClients"];

    // RPC와 함께 쓸 수 없는 함수 지정자다.
    private static readonly string[] Conflicts =
        ["EditorOnly", "Pure", "Notify", "Cheat", "EditorButton", "ScriptCallable", "ScriptOverridable", "ScriptGetter", "ScriptSetter"];

    private static readonly string[] DescriptorKeys = ["target", "reliable", "skipOwner", "rateLimit", "burst", "validate"];

    public static bool IsFlagKey(string key) => FlagKeys.Contains(key);

    public static bool IsTextKey(string key) => TextKeys.Contains(key);

    public static bool IsNumberKey(string key) => NumberKeys.Contains(key);

    // 지정자의 값과 짝을 본다(RMC3510·RMC3511, 다른 지정자와의 짝은 RMC3512). keys는 함수에 쓴 모든 지정자다.
    public static RpcFunctionSpec Parse(IReadOnlySet<string> keys, IReadOnlyDictionary<string, string> texts, IReadOnlyDictionary<string, string> numbers,
        string symbol)
    {
        MetadataException Value(string message, string hint) => new($"{symbol}: {message}", "RMC3510", hint);
        MetadataException Pair(string message, string hint) => new($"{symbol}: {message}", "RMC3511", hint);
        if (!keys.Contains("Rpc"))
        {
            string? lone = FlagKeys.Concat(TextKeys).Concat(NumberKeys).FirstOrDefault(keys.Contains);
            return lone is null ? RpcFunctionSpec.None
                : throw Pair($"{lone} needs Rpc", $"{lone} describes a remote call; add Rpc = \"Server\", \"OwnerClient\" or \"AllClients\", or remove {lone}.");
        }

        string target = texts["Rpc"];
        if (!Targets.Contains(target))
        {
            throw Value($"Rpc = \"{target}\" is unknown", $"Use one of {string.Join(", ", Targets)}.");
        }

        if (Conflicts.FirstOrDefault(keys.Contains) is string conflict)
        {
            throw new MetadataException($"{symbol}: Rpc cannot be combined with {conflict}", "RMC3512",
                $"A remote call only runs a function on another machine; remove {conflict}, or call the RPC from a separate function.");
        }

        if (keys.Contains("Reliable") == keys.Contains("Unreliable"))
        {
            throw Pair("an RPC is either Reliable or Unreliable",
                "Write Reliable for a call that must arrive, or Unreliable for one that may be lost (effects, frequent updates).");
        }

        if (keys.Contains("SkipOwner") && target != "AllClients")
        {
            throw Pair($"SkipOwner does not apply to Rpc = \"{target}\"", "SkipOwner leaves the owning connection out of an AllClients call.");
        }

        if (target != "Server" && new[] { "NetRateLimit", "NetBurst", "Validate" }.FirstOrDefault(keys.Contains) is string serverOnly)
        {
            throw Pair($"{serverOnly} does not apply to Rpc = \"{target}\"", $"{serverOnly} guards the server against calls from clients; use it with Rpc = \"Server\".");
        }

        if (keys.Contains("NetBurst") && !keys.Contains("NetRateLimit"))
        {
            throw Pair("NetBurst needs NetRateLimit", "NetBurst is the number of calls accepted at once above NetRateLimit; add NetRateLimit.");
        }

        string rate = numbers.GetValueOrDefault("NetRateLimit") ?? "";
        if (rate.Length != 0 && !(EditorSpecifiers.ParseReal(rate) is > 0.0 and < double.PositiveInfinity))
        {
            throw Value($"NetRateLimit = {rate} is not a positive number", "NetRateLimit is the number of calls accepted per second, for example 10.");
        }

        uint burst = 0;
        if (numbers.TryGetValue("NetBurst", out string? token) &&
            (!uint.TryParse(token, NumberStyles.None, CultureInfo.InvariantCulture, out burst) || burst is 0 or > MaxBurst))
        {
            throw Value($"NetBurst = {token} is out of range", $"NetBurst is an integer from 1 to {MaxBurst}.");
        }

        string validate = texts.GetValueOrDefault("Validate") ?? "";
        if (keys.Contains("Validate") && !Specifiers.IsAsciiIdentifier(validate))
        {
            throw Value($"Validate must be an ASCII identifier: \"{validate}\"", "Validate names a member function of the same class, for example \"CanFire\".");
        }

        return new RpcFunctionSpec
        {
            Target = target,
            Reliable = keys.Contains("Reliable"),
            SkipOwner = keys.Contains("SkipOwner"),
            RateLimit = rate,
            Burst = burst,
            Validate = validate
        };
    }

    [GeneratedRegex(@"^(::)?[A-Za-z_][A-Za-z0-9_]*(::[A-Za-z_][A-Za-z0-9_]*)+\z", RegexOptions.CultureInvariant)]
    private static partial Regex SenderTarget();

    // ROCKS_RPC_SENDER의 자리와 인자의 모양을 본다(두 앞단이 함께 쓴다). 가리키는 함수는 Validate가 본다.
    public static void CheckSender(string symbol, string name, string rpc, bool isStruct)
    {
        if (isStruct)
        {
            throw new MetadataException($"{symbol}: ROCKS_RPC_SENDER applies to ROCKS_CLASS functions only", "RMC3514", "RPC functions belong to classes.");
        }

        if (!Specifiers.IsAsciiIdentifier(name) || !SenderTarget().IsMatch(rpc))
        {
            throw new MetadataException($"{symbol}: ROCKS_RPC_SENDER needs a function name and Class::Function, not '{rpc}'", "RMC3514",
                "Write ROCKS_RPC_SENDER(SendName, Class::Name) with the class that contains it and the name of its RPC function.");
        }
    }

    // 모듈이 선언한 RPC의 모양·매개변수·보내는 함수·검증 함수와 클래스의 RPC 수를 본다. 매개변수의 값 종류가 정해진 뒤에 부른다. models는 클래스와
    // interface다.
    public static void Validate(IEnumerable<ClassModel> models, Func<string, ClassModel> find)
    {
        foreach (ClassModel model in models)
        {
            foreach (FunctionModel function in model.Functions)
            {
                if (function.Spec.Rpc.IsRpc)
                {
                    CheckShape(model, function);
                    CheckValidator(model, function);
                }

                foreach (FieldModel parameter in function.Parameters)
                {
                    CheckParameter(function, parameter, find);
                }
            }

            CheckSenders(model);
            CheckCount(model, find);
        }
    }

    private static MetadataException Rejected(FunctionModel function, string message, string rule, string hint) =>
        new MetadataException($"{function.Owner}::{function.Name}: {message}", rule, hint).At(function.Site);

    private static void CheckShape(ClassModel model, FunctionModel function)
    {
        string? problem = model.IsInterface ? "an interface function cannot be an RPC"
            : function.IsStatic ? "a static function cannot be an RPC"
            : function.IsConst ? "a const function cannot be an RPC"
            : function.Result is not null || function.ReturnsResult ? "an RPC must return void" : null;
        if (problem is not null)
        {
            throw Rejected(function, problem, "RMC3512",
                "Declare the RPC as a non-const member function of a ROCKS_CLASS that returns void; the caller does not wait for the other machine. " +
                "Send an answer with another RPC or a replicated field.");
        }
    }

    private static void CheckParameter(FunctionModel function, FieldModel parameter, Func<string, ClassModel> find)
    {
        MetadataException Fail(string message, string hint) => Rejected(function, $"parameter '{parameter.Name}': {message}", "RMC3513", hint);
        if (!function.Spec.Rpc.IsRpc)
        {
            if (!parameter.Spec.Net.IsEmpty)
            {
                throw Fail("ROCKS_PARAMETER needs an RPC function", "Its specifiers tell how the argument is sent; add Rpc to the function, or remove ROCKS_PARAMETER.");
            }

            return;
        }

        if (NetSpecifiers.DeltaContainerOf(parameter.NativeSpelling) is (string container, string plain))
        {
            throw Fail($"{container} cannot be an RPC argument", $"{container} sends changed elements of a field; pass a rocks::{plain}.");
        }

        // 값 지정자의 규칙은 필드와 같다. 진단만 매개변수의 것으로 바꾼다.
        try
        {
            NetSpecifiers.CheckKind(parameter, find);
        }
        catch (MetadataException error)
        {
            throw Fail(error.Message[$"{parameter.Owner}::{parameter.Name}: ".Length..], error.Hint);
        }
    }

    // 검증 함수가 같은 클래스에 하나만 있는지다. 매개변수·반환·const는 생성 static_assert가 본다.
    private static void CheckValidator(ClassModel model, FunctionModel function)
    {
        string name = function.Spec.Rpc.Validate;
        if (name.Length == 0)
        {
            return;
        }

        int count = model.UnreflectedFunctions.Count(other => other.Name == name) + model.Functions.Count(other => other.Name == name);
        if (count != 1)
        {
            throw Rejected(function, count == 0 ? $"Validate = \"{name}\" names no member function of this class" : $"the validation function {name} is overloaded", "RMC3515",
                $"Declare one `bool {name}(<the parameters of {function.Name}>) const noexcept` in {model.Name}.");
        }
    }

    private static void CheckSenders(ClassModel model)
    {
        Dictionary<string, RpcSenderModel> senders = new(StringComparer.Ordinal);
        foreach (RpcSenderModel sender in model.RpcSenders)
        {
            MetadataException Fail(string message, string hint) => new MetadataException($"{model.Name}::{sender.Name}: {message}", "RMC3514", hint).At(sender.Site);
            string owner = sender.Rpc[..^sender.Function.Length].TrimEnd(':').TrimStart(':');
            bool ownClass = owner.Length != 0 && (model.Name == owner || model.Name.EndsWith("::" + owner, StringComparison.Ordinal));
            FunctionModel? function = ownClass ? model.Functions.FirstOrDefault(candidate => candidate.Name == sender.Function) : null;
            if (function is null || !function.Spec.Rpc.IsRpc)
            {
                throw Fail($"ROCKS_RPC_SENDER target '{sender.Rpc}' is not an RPC declared in this class",
                    $"Write ROCKS_RPC_SENDER({sender.Name}, {model.Name[(model.Name.LastIndexOf(':') + 1)..]}::<RPC function>) after the ROCKS_FUNCTION(Rpc = …) declaration.");
            }

            if (sender.Site.Line < function.Site.Line)
            {
                throw Fail($"ROCKS_RPC_SENDER is written before {function.Name}", "Move it below the declaration of the RPC function; it takes the parameters from there.");
            }

            if (!senders.TryAdd(function.Name, sender))
            {
                throw Fail($"{function.Name} already has the sending function {senders[function.Name].Name}", "Keep one ROCKS_RPC_SENDER for each RPC.");
            }
        }

        if (model.Functions.FirstOrDefault(function => function.Spec.Rpc.IsRpc && !senders.ContainsKey(function.Name)) is FunctionModel missing)
        {
            throw Rejected(missing, "the RPC has no sending function", "RMC3514",
                $"Write ROCKS_RPC_SENDER(Send{missing.Name}, {model.Name[(model.Name.LastIndexOf(':') + 1)..]}::{missing.Name}) after the declaration.");
        }
    }

    private static void CheckCount(ClassModel model, Func<string, ClassModel> find)
    {
        int own = model.Functions.Count(function => function.Spec.Rpc.IsRpc);
        if (own == 0)
        {
            return;
        }

        int count = own;
        for (string ancestor = model.Base; ancestor.Length != 0 && ancestor != "rocks::Object"; ancestor = find(ancestor).Base)
        {
            count += find(ancestor).Functions.Count(function => function.Spec.Rpc.IsRpc);
        }

        if (count > MaxRpcs)
        {
            throw new MetadataException($"{model.Name}: {count} RPC functions including inherited ones, at most {MaxRpcs} are allowed", "RMC3516",
                "Move some of them to a component, or merge calls that differ only in an argument.").At(model.Site);
        }
    }

    // FunctionNetMeta의 지정 초기화다(칸 순서는 Meta/FunctionNetMeta.h 선언 순서).
    public static string Initializer(RpcFunctionSpec rpc)
    {
        List<string> cells = [$".target = RpcTarget::{rpc.Target}"];
        if (rpc.Reliable)
        {
            cells.Add(".reliable = true");
        }

        if (rpc.SkipOwner)
        {
            cells.Add(".skipOwner = true");
        }

        if (rpc.RateLimit.Length != 0)
        {
            cells.Add($".rateLimit = {NetSpecifiers.Real(rpc.RateLimit)}");
        }

        if (rpc.Burst != 0)
        {
            cells.Add($".burst = {rpc.Burst}u");
        }

        return $"{{{string.Join(", ", cells)}}}";
    }

    // descriptor 함수 항목의 net 칸이다. RPC가 아니면 null이다.
    public static void Write(Utf8JsonWriter json, RpcFunctionSpec rpc)
    {
        if (!rpc.IsRpc)
        {
            json.WriteNull("net");
            return;
        }

        json.WriteStartObject("net");
        json.WriteString("target", rpc.Target);
        json.WriteBoolean("reliable", rpc.Reliable);
        json.WriteBoolean("skipOwner", rpc.SkipOwner);
        json.WriteString("rateLimit", rpc.RateLimit);
        json.WriteNumber("burst", rpc.Burst);
        json.WriteString("validate", rpc.Validate);
        json.WriteEndObject();
    }

    // descriptor의 net 칸을 읽는다. flags는 그 함수의 flag다. 원본 선언과 같은 규칙으로 다시 본다.
    public static RpcFunctionSpec Read(JsonElement function, IReadOnlyCollection<string> flags, Func<string, MetadataException> invalid)
    {
        JsonElement value = function.GetProperty("net");
        if (value.ValueKind == JsonValueKind.Null)
        {
            return RpcFunctionSpec.None;
        }

        if (value.ValueKind != JsonValueKind.Object ||
            !value.EnumerateObject().Select(property => property.Name).Order(StringComparer.Ordinal).SequenceEqual(DescriptorKeys.Order(StringComparer.Ordinal)))
        {
            throw invalid("function net");
        }

        string Text(string key) => value.GetProperty(key).ValueKind == JsonValueKind.String ? value.GetProperty(key).GetString()! : throw invalid("function net " + key);
        bool Flag(string key) => value.GetProperty(key).ValueKind is JsonValueKind.True or JsonValueKind.False ? value.GetProperty(key).GetBoolean()
            : throw invalid("function net " + key);
        HashSet<string> keys = new(flags, StringComparer.Ordinal) { "Rpc", Flag("reliable") ? "Reliable" : "Unreliable" };
        Dictionary<string, string> texts = new(StringComparer.Ordinal) { ["Rpc"] = Text("target") };
        Dictionary<string, string> numbers = new(StringComparer.Ordinal);
        void Add(Dictionary<string, string> cells, string key, string text)
        {
            if (text.Length != 0)
            {
                keys.Add(key);
                cells.Add(key, text);
            }
        }

        if (Flag("skipOwner"))
        {
            keys.Add("SkipOwner");
        }

        uint burst = value.GetProperty("burst").TryGetUInt32(out uint number) ? number : throw invalid("function net burst");
        Add(texts, "Validate", Text("validate"));
        Add(numbers, "NetRateLimit", Text("rateLimit"));
        Add(numbers, "NetBurst", burst != 0 ? burst.ToString(CultureInfo.InvariantCulture) : "");
        if (keys.Contains("Static") || keys.Contains("Const") || keys.Contains("ReturnsResult") || function.GetProperty("result").ValueKind != JsonValueKind.Null)
        {
            throw invalid("function net shape");
        }

        try
        {
            return Parse(keys, texts, numbers, "function net");
        }
        catch (Exception exception) when (exception is MetadataException or FormatException)
        {
            // 원본 선언의 오류가 아니라 descriptor가 틀린 것이다.
            throw invalid(exception.Message);
        }
    }
}
