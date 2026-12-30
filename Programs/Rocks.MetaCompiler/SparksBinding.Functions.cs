using System.Text.Json;
using System.Text.RegularExpressions;
using Rocks.Tooling.Common;

namespace Rocks.MetaCompiler;

// Sparks binding schema의 함수(`functions` — Docs/Design/SparksBinding.ko.md EI1b B11–B16)다. ROCKS_FUNCTION(ScriptCallable)만 싣고, 이름은
// ScriptName 또는 도구 이름(Result 함수의 `TryX` → `X`), 매개변수·반환 표기는 필드와 같은 B4 표의 최상위 열이다. 첫 매개변수가 ClassRef<Base>면
// generic 함수(`typeParameters` — B14 개정 10)다.
internal static partial class SparksBinding
{
    private const string FunctionRemedy = "remove ScriptCallable from the function";

    private const string TryPrefix = "Try";

    // generic 함수(B14 개정 10)의 타입 매개변수 이름이다(하나뿐이다).
    private const string TypeParameterName = "T";

    // perSecond 매개변수가 될 수 있는 Sparks 형식이다(B11 — 이동·회전 속도).
    private static readonly HashSet<string> PerSecondTypes = new(StringComparer.Ordinal) { "float32", "float64", "vec2", "vec3", "vec4", "Rotator" };

    // 매개변수 이름은 lowerCamel ASCII다(SL 10.2 — 영문 소문자로 시작, 영문자·숫자).
    private static readonly Regex LowerCamel = new(@"^[a-z][A-Za-z0-9]*\z", RegexOptions.CultureInvariant, RegexLimits.MatchTimeout);

    // 노출 함수 하나의 규칙이다: 노출 타입의 함수, EditorOnly 아님, 이름·hook 충돌, 매개변수 이름, 표기, perSecond.
    private static void CheckFunction(SchemaModel schema, ClassModel owner, FunctionModel function, SparksNames names)
    {
        string symbol = owner.Name + "::" + function.Name;
        bool hiddenOwner = IsHiddenEditorOnly(owner);
        if (hiddenOwner || function.Spec.EditorOnly)
        {
            throw new MetadataException($"{symbol}: an EditorOnly function{(hiddenOwner ? " of the EditorOnly type " + owner.Name : "")} cannot be called from Sparks", "RMC2607",
                "Editor-only functions are not in shipping builds; remove ScriptCallable (editor buttons come with @editorButton).").At(function.Site);
        }

        if (!owner.ScriptType)
        {
            throw new MetadataException($"{symbol}: the function is callable from Sparks but {owner.Name} is not a Sparks type", "RMC2608",
                "Add ScriptType (or ScriptExtensible) to the type, or remove ScriptCallable from the function.").At(function.Site);
        }

        string source = function.Spec.ScriptName.Length != 0 ? $"ScriptName '{function.Spec.ScriptName}'" : $"'{function.EffectiveToolName}'";
        string name = FunctionName(function) ?? throw new MetadataException(
            $"{symbol}: Sparks function name from {source} must be PascalCase letters and digits without a Try prefix", "RMC2604",
            "Use ScriptName = \"PascalName\" (SL 10.3: Result functions named TryX are shown as X; other names keep no Try prefix and no underscores).").At(function.Site);
        if (names.IsReserved(name))
        {
            throw new MetadataException($"{symbol}: Sparks function name '{name}' is a reserved Sparks name", "RMC2606",
                "Expose the function under another name with ScriptName = \"...\" (prelude, built-in, core engine type and context names cannot be member names — " +
                "a member would hide them in derived Sparks classes).").At(function.Site);
        }

        if (Kind(schema, owner) == "object" && names.HookFor(name) is string hook)
        {
            throw new MetadataException($"{symbol}: Sparks function name '{name}' collides with the lifecycle hook '{hook}'", "RMC2606",
                "Expose the function under another name with ScriptName = \"...\" (for example RequestDestroy for Destroy).").At(function.Site);
        }

        bool generic = Constraint(schema, function, symbol) is not null;
        foreach (FieldModel parameter in ScriptParameters(function, generic))
        {
            if (!LowerCamel.IsMatch(parameter.Name))
            {
                throw new MetadataException($"{symbol}: parameter name '{parameter.Name}' must be lowerCamel letters and digits for Sparks", "RMC2604",
                    "Rename the C++ parameter (Sparks shows C++ parameter names as they are).").At(function.Site);
            }

            if (names.Keywords.Contains(parameter.Name))
            {
                throw new MetadataException($"{symbol}: parameter name '{parameter.Name}' is a Sparks keyword", "RMC2606",
                    "Rename the C++ parameter.").At(function.Site);
            }

            string shown = Notation(schema, parameter, $"{symbol}: parameter '{parameter.Name}'", topLevel: true, FunctionRemedy);

            // 컨테이너 매개변수는 값 Array만 열었다(ScriptRuntime 27장 31.6절 — 링크가 같은 것을 거부한다).
            if (parameter.Kind is "Map" or "Set" || shown == "Array<Tag>")
            {
                throw new MetadataException($"{symbol}: parameter '{parameter.Name}' of the type {shown} cannot be shown to Sparks yet (container parameters are value Arrays only)",
                    "RMC2601", "Take an Array of non-tag elements, or remove ScriptCallable.").At(function.Site);
            }
        }

        foreach (string perSecond in function.Spec.ScriptPerSecond)
        {
            FieldModel parameter = ScriptParameters(function, generic).FirstOrDefault(parameter => parameter.Name == perSecond) ?? throw new MetadataException(
                $"{symbol}: ScriptPerSecond names '{perSecond}', which is not a parameter", "RMC2603", "List parameter names of the function.").At(function.Site);
            string type = Notation(schema, parameter, symbol, topLevel: true, FunctionRemedy);
            if (!PerSecondTypes.Contains(type))
            {
                throw new MetadataException($"{symbol}: per-second parameter '{perSecond}' has the type {type}", "RMC2601",
                    "Per-second parameters are float32, float64, vec2, vec3, vec4 or Rotator rates.").At(function.Site);
            }
        }

        _ = Returns(schema, function, symbol);
    }

    // 함수의 Sparks 이름이다(B13): ScriptName, 없으면 도구 이름 — Result 함수는 `Try` + 대문자를 뗀다. 결과가 PascalCase ASCII가 아니거나
    // `Try` + 대문자로 시작하면 null이다. import 함수는 descriptor의 최종 이름이다.
    private static string? FunctionName(FunctionModel function)
    {
        if (function.Imported)
        {
            return function.Spec.ScriptName.Length != 0 ? function.Spec.ScriptName : null;
        }

        // ScriptName도 Try 접두를 쓸 수 없다(SL 8장 — 노출 API 이름).
        string name = function.Spec.ScriptName.Length != 0 ? function.Spec.ScriptName : function.EffectiveToolName;
        if (function.Spec.ScriptName.Length == 0 && function.ReturnsResult && StartsWithTry(name))
        {
            name = name[TryPrefix.Length..];
        }

        return Specifiers.IsScriptName(name) && !StartsWithTry(name) ? name : null;
    }

    // 노출 함수의 최종 Sparks 이름이다(descriptor scriptName — B15). 계산 속성 접근자는 속성 이름(B36), 노출하지 않은 함수는 ""다.
    public static string ScriptFunctionName(FunctionModel function) =>
        function.Spec.ScriptExposed ? FunctionName(function) ?? "" : function.Spec.ScriptProperty;

    public static bool StartsWithTry(string name) =>
        name.Length > TryPrefix.Length && name.StartsWith(TryPrefix, StringComparison.Ordinal) && char.IsAsciiLetterUpper(name[TryPrefix.Length]);

    // generic 함수(B14 개정 10)면 첫 매개변수 ClassRef<Base>의 Base 이름(타입 매개변수 제약), 아니면 null이다. Base는 노출 object 타입이어야
    // 한다(RMC2601 — ClassRef<rocks::Object>는 호출 frame 검사가 먼저 RMC2704로 거부한다).
    private static string? Constraint(SchemaModel schema, FunctionModel function, string symbol)
    {
        if (function.Parameters.Count == 0 || function.Parameters[0].Kind != "ClassReference")
        {
            return null;
        }

        ClassModel target = schema.Find(function.Parameters[0].Reference!);
        if (!target.ScriptType || Kind(schema, target) != "object")
        {
            throw new MetadataException($"{symbol}: the type argument constraint {target.Name} is not a Sparks object type", "RMC2601",
                $"A generic Sparks function takes ClassRef<Base> of a ScriptType object class first; add ScriptType to {target.Name}, or {FunctionRemedy}.")
                .At(function.Site);
        }

        return TypeName(target);
    }

    // schema에 싣는 매개변수다(generic이면 첫 ClassRef를 뺀다 — host가 타입 인자로 채운다).
    private static IEnumerable<FieldModel> ScriptParameters(FunctionModel function, bool generic) =>
        generic ? function.Parameters.Skip(1) : function.Parameters;

    // 반환 표기다(B14): void면 null, Result<void>면 "Result<void>", 값 T, Result<T>는 "Result<T>"(T가 nullable 표기면 RMC2601). generic 함수의 제약
    // 대상 객체 참조 반환은 `T?`, ScriptNonNull이면 객체 참조 반환의 `?`를 뗀다(개정 10).
    private static string? Returns(SchemaModel schema, FunctionModel function, string symbol)
    {
        bool reference = function.Result is FieldModel { Kind: "ObjectReference" or "WeakObjectReference" };
        if (function.Spec.ScriptNonNull && (!reference || function.ReturnsResult))
        {
            throw new MetadataException($"{symbol}: ScriptNonNull needs an object reference result without Result", "RMC2603",
                "ScriptNonNull shows a WeakObjectRef<T> result as T instead of T?; remove it from functions with other results.").At(function.Site);
        }

        if (function.Result is not FieldModel result)
        {
            return function.ReturnsResult ? "Result<void>" : null;
        }

        string type = Constraint(schema, function, symbol) is not null && reference && result.Reference == function.Parameters[0].Reference
            ? TypeParameterName + "?"
            : Notation(schema, result, $"{symbol}: the return type", topLevel: true, FunctionRemedy);
        if (function.Spec.ScriptNonNull)
        {
            type = type[..^1];
        }

        // 컨테이너 반환은 값 Array만 열었다(ScriptRuntime 27장 31.4절 i3-D2 — 링크가 같은 것을 거부한다): Map·Set, Tag 원소, Result<Array>는
        // 쓰는 곳이 생길 때 연다.
        if (result.Kind is "Map" or "Set" || (result.Kind == "Array" && (function.ReturnsResult || type == "Array<Tag>")))
        {
            throw new MetadataException($"{symbol}: {(function.ReturnsResult ? "Result<" + type + ">" : type)} cannot be shown to Sparks yet (container results are value Arrays only)", "RMC2601",
                "Return an Array of non-tag elements without Result, or remove ScriptCallable.").At(function.Site);
        }

        if (!function.ReturnsResult)
        {
            return type;
        }

        if (type.EndsWith('?'))
        {
            throw new MetadataException($"{symbol}: Result<{type}> cannot be shown to Sparks (a Result value is never null)", "RMC2601",
                "Return a non-null value type in Result, return T? without Result, or remove ScriptCallable.").At(function.Site);
        }

        // Result<TagSet>은 소비자가 없어 열지 않았다(ScriptRuntime 18장 22.5절 a2-D1).
        if (type == "TagSet")
        {
            throw new MetadataException($"{symbol}: Result<TagSet> cannot be shown to Sparks", "RMC2601",
                "Return TagSet without Result, or remove ScriptCallable.").At(function.Site);
        }

        return "Result<" + type + ">";
    }

    // 타입의 functions 배열이다(B16 — 노출 함수가 없으면 쓰지 않는다, 선언 순서, 기본값인 key는 생략). 재정의 가능 함수(ScriptRuntime 40장 a-D2)는
    // overridable·abstract(순수 가상)·const를 싣고, IR-D14 재정의는 id가 interface 함수 ID이고 interface가 그 interface의 Sparks 이름이다.
    private static void WriteFunctions(Utf8JsonWriter json, SchemaModel schema, ClassModel type)
    {
        List<FunctionModel> functions = [.. type.Functions.Where(function => function.Spec.ScriptExposed)];
        if (functions.Count == 0)
        {
            return;
        }

        json.WriteStartArray("functions");
        foreach (FunctionModel function in functions)
        {
            string symbol = type.Name + "::" + function.Name;
            json.WriteStartObject();
            json.WriteString("name", FunctionName(function));
            json.WriteString("id", function.Spec.ScriptOverridable ? function.DispatchId : function.Id);
            if (function.IsStatic)
            {
                json.WriteBoolean("static", true);
            }

            if (function.Spec.ScriptOverridable)
            {
                json.WriteBoolean("overridable", true);
                if (function.ScriptAbstract)
                {
                    json.WriteBoolean("abstract", true);
                }

                if (function.IsConst)
                {
                    json.WriteBoolean("const", true);
                }

                if (function.InterfaceType.Length != 0)
                {
                    json.WriteString("interface", TypeName(schema.Find(function.InterfaceType)));
                }
            }

            string? constraint = Constraint(schema, function, symbol);
            if (constraint is not null)
            {
                json.WriteStartArray("typeParameters");
                json.WriteStartObject();
                json.WriteString("name", TypeParameterName);
                json.WriteString("constraint", constraint);
                json.WriteEndObject();
                json.WriteEndArray();
            }

            List<FieldModel> parameters = [.. ScriptParameters(function, constraint is not null)];
            if (parameters.Count != 0)
            {
                json.WriteStartArray("parameters");
                foreach (FieldModel parameter in parameters)
                {
                    json.WriteStartObject();
                    json.WriteString("name", parameter.Name);
                    json.WriteString("type", Notation(schema, parameter, symbol, topLevel: true, FunctionRemedy));
                    if (function.Spec.ScriptPerSecond.Contains(parameter.Name, StringComparer.Ordinal))
                    {
                        json.WriteBoolean("perSecond", true);
                    }

                    json.WriteEndObject();
                }

                json.WriteEndArray();
            }

            if (Returns(schema, function, symbol) is string returns)
            {
                json.WriteString("returns", returns);
            }

            if (function.Spec.ScriptEffects.Count != 0)
            {
                json.WriteStartArray("effects");
                foreach (string effect in function.Spec.ScriptEffects)
                {
                    json.WriteStringValue(effect);
                }

                json.WriteEndArray();
            }

            if (function.Spec.Pure)
            {
                json.WriteBoolean("pure", true);
            }

            if (function.Spec.ScriptOneShot)
            {
                json.WriteBoolean("oneShot", true);
            }

            if (function.Spec.ScriptStageDeferred)
            {
                json.WriteBoolean("deferred", true);
            }

            json.WriteEndObject();
        }

        json.WriteEndArray();
    }
}
